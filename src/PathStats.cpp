#include "nix-tree/PathStats.h"

#include <algorithm>
#include <map>
#include <set>

#include "nix-tree/Progress.h"
#include "nix-tree/Timing.h"

namespace nix_tree {
namespace {

using Edges = std::vector<std::vector<size_t>>;

// A path disappears when removing v exactly when every route from the
// synthetic root to that path passes through v. Sum the dominator subtrees.
std::vector<long long> addedSizes(
    const Edges& refs, const Edges& parents,
    const std::vector<const StorePath<Unit>*>& paths) {
  const size_t root = paths.size();
  const size_t none = refs.size();
  // Iterative DFS postorder. Unreachable nodes keep rank 'none'.
  std::vector<size_t> rank(none, none), order;
  std::vector<std::pair<size_t, size_t>> stack{{root, 0}};
  rank[root] = 0;
  while (!stack.empty()) {
    auto& [v, next] = stack.back();
    if (next == refs[v].size()) {
      rank[v] = order.size();
      order.push_back(v);
      stack.pop_back();
    } else {
      size_t child = refs[v][next++];
      if (rank[child] == none) {
        rank[child] = 0;
        stack.emplace_back(child, 0);
      }
    }
  }

  // In reverse postorder, the immediate dominator is the nearest common
  // dominator of the predecessors. Only cycles require further refinement.
  std::vector<size_t> idom(none, none);
  idom[root] = root;
  bool changed;
  do {
    changed = false;
    for (auto it = order.rbegin() + 1; it != order.rend(); ++it) {
      size_t v = *it, common = none;
      for (size_t p : parents[v]) {
        if (idom[p] == none) continue;
        if (common == none) common = p;
        while (common != p) {
          if (rank[common] < rank[p])
            common = idom[common];
          else
            p = idom[p];
        }
      }
      if (idom[v] != common) {
        idom[v] = common;
        changed = true;
      }
    }
  } while (changed);

  std::vector<long long> added(none);
  for (size_t v : order) {
    if (v == root) break;
    added[v] += paths[v]->size;
    added[idom[v]] += added[v];
  }
  return added;
}

}  // namespace

StoreEnv<PathStats> calculatePathStats(const StoreEnv<Unit>& env,
                                       Timing* timing, Progress* progress) {
  Timing::Section section(timing, "path stats");
  auto paths = seAll(env);
  const size_t n = paths.size();
  std::unordered_map<StoreName, size_t> index;
  index.reserve(n);
  std::map<std::string, std::vector<size_t>> groups;
  for (size_t i = 0; i < n; ++i) {
    index.emplace(paths[i]->name, i);
    groups[storeNameToShortText(paths[i]->name)].push_back(i);
  }

  Edges refs(n + 1), parents(n + 1);
  for (size_t i = 0; i <= n; ++i) {
    const auto& names = i == n ? env.roots : paths[i]->refs;
    for (const auto& name : names) {
      auto it = index.find(name);
      if (it == index.end())
        throw std::runtime_error("Missing store path: " +
                                 storeNameToPath(name));
      refs[i].push_back(it->second);
      parents[it->second].push_back(i);
    }
  }
  std::vector<long long> added;
  {
    Timing::Section phase(timing, "  added size");
    added = addedSizes(refs, parents, paths);
  }

  StoreEnv<PathStats> out;
  out.roots = env.roots;
  out.paths.reserve(n);
  // Reuse one traversal buffer and generation marks for all closures.
  std::vector<size_t> visited(n, n), pending;
  if (progress) progress->determinate("computing stats", n);
  for (size_t i = 0; i < n; ++i) {
    const auto& p = *paths[i];
    PathStats stats;
    stats.addedSize = added[i];
    pending.push_back(i);
    visited[i] = i;
    while (!pending.empty()) {
      size_t v = pending.back();
      pending.pop_back();
      stats.totalSize += paths[v]->size;
      for (size_t child : refs[v]) {
        if (visited[child] == i) continue;
        visited[child] = i;
        pending.push_back(child);
      }
    }
    auto& names = stats.immediateParents;
    for (size_t parent : parents[i])
      if (parent != n) names.push_back(paths[parent]->name);
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    out.paths.emplace(
        p.name, StorePath<PathStats>{p.name, p.size, p.refs, std::move(stats),
                                     p.signatures});
    if (progress) progress->advance(i + 1);
  }

  for (const auto& [_, group] : groups) {
    if (group.size() < 2) continue;
    int chars = 0;
    std::set<std::string> labels;
    do {
      chars += 2;
      labels.clear();
      for (size_t i : group)
        labels.insert(
            storeNameToShortTextWithDisambiguation(chars, paths[i]->name));
    } while (labels.size() < group.size() && chars < 32);
    for (size_t i : group)
      out.paths.at(paths[i]->name).payload.disambiguationChars = chars;
  }
  return out;
}

Route shortestPathTo(const StoreEnv<PathStats>& env, const StoreName& name) {
  using Node = const StorePath<PathStats>*;
  std::unordered_map<Node, Node> parent;
  Route queue;
  auto enqueue = [&](const StoreName& key, Node prev) {
    auto* p = &seLookup(env, key);
    if (parent.emplace(p, prev).second) queue.push_back(p);
  };
  for (const auto& root : env.roots) enqueue(root, nullptr);
  for (size_t i = 0; i < queue.size(); ++i) {
    auto* p = queue[i];
    if (p->name == name) {
      Route route;
      for (; p; p = parent.at(p)) route.push_back(p);
      std::reverse(route.begin(), route.end());
      return route;
    }
    for (const auto& child : p->refs) enqueue(child, p);
  }
  return {};
}

std::vector<Route> whyDepends(const StoreEnv<PathStats>& env,
                              const StoreName& name) {
  // Mark ancestors first, then enumerate only complete routes in input order.
  using Node = const StorePath<PathStats>*;
  auto* target = &seLookup(env, name);
  std::unordered_set<Node> ancestors{target}, active;
  Route pending{target};
  while (!pending.empty()) {
    auto* p = pending.back();
    pending.pop_back();
    for (const auto& key : p->payload.immediateParents) {
      auto* parent = &seLookup(env, key);
      if (ancestors.insert(parent).second) pending.push_back(parent);
    }
  }

  std::vector<Route> routes;
  Route route;
  size_t remaining = 1'000'000;
  auto visit = [&](auto&& self, Node p) -> void {
    if (!ancestors.contains(p) || !active.insert(p).second) return;
    --remaining;
    route.push_back(p);
    if (p == target) {
      routes.push_back(route);
    } else {
      for (const auto& child : p->refs) {
        if (!remaining || routes.size() >= maxDependencyRoutes) break;
        self(self, &seLookup(env, child));
      }
    }
    route.pop_back();
    active.erase(p);
  };
  for (auto* root : seGetRoots(env)) {
    if (!remaining || routes.size() >= maxDependencyRoutes) break;
    visit(visit, root);
  }
  return routes;
}

}  // namespace nix_tree

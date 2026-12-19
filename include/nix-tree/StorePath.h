#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace nix_tree {

// Boost-style hashCombine.
inline void hashCombine(std::size_t& seed, std::size_t v) noexcept {
  seed ^= v + 0x9e3779b9 + (seed << 6) + (seed >> 2);
}

// The Nix store directory. The default "/nix/store/" is special-cased (it is
// what almost everyone uses) so we can avoid storing the prefix on every path.
struct NixStore {
  bool is_default = true;       // true => "/nix/store/"
  std::string dir;              // only meaningful when !is_default

  std::string withSep() const;  // always with a trailing '/'
  bool operator==(const NixStore&) const = default;
  bool operator<(const NixStore& o) const {
    if (is_default != o.is_default) return is_default < o.is_default;
    return dir < o.dir;
  }
};

struct NixPathSignature {
  std::string keyName;
  std::string signature;
  bool operator==(const NixPathSignature&) const = default;
};

// The name portion of a store path, e.g. "abc123...-foo-1.0" (without the
// store directory prefix). Pairs the owning store with the name.
struct StoreName {
  NixStore ns;
  std::string name;

  bool operator==(const StoreName&) const = default;
  bool operator!=(const StoreName&) const = default;
  bool operator<(const StoreName& o) const {
    if (ns < o.ns) return true;
    if (o.ns < ns) return false;
    return name < o.name;
  }
};

}  // namespace nix_tree

template <>
struct std::hash<nix_tree::StoreName> {
  std::size_t operator()(const nix_tree::StoreName& sn) const noexcept {
    std::size_t h = std::hash<bool>{}(sn.ns.is_default);
    nix_tree::hashCombine(h, std::hash<std::string>{}(sn.ns.dir));
    nix_tree::hashCombine(h, std::hash<std::string>{}(sn.name));
    return h;
  }
};

namespace nix_tree {

// Try to construct a StoreName from a full filesystem path. Returns
// nullopt if `path` does not live under the store directory.
std::optional<StoreName> mkStoreName(const NixStore& ns,
                                     const std::string& path);

std::string storeNameToText(const StoreName& sn);
std::string storeNameToPath(const StoreName& sn);

// The short name is everything after the first '-' (the hash). e.g.
// "abc123-foo-1.0" -> "foo-1.0".
std::string storeNameToShortText(const StoreName& sn);

// Splits at the first '-', returning {hashIncludingDash, rest}.
// e.g. "abc123-foo-1.0" -> {"abc123-", "foo-1.0"}.
std::pair<std::string, std::string>
storeNameToSplitShortText(const StoreName& sn);

// When several paths share a short name, disambiguate by prepending `n`
// characters of the hash: e.g. n=4 -> "abc1...-foo-1.0". n=0 returns the
// plain short name.
std::string storeNameToShortTextWithDisambiguation(int n, const StoreName& sn);

// A node in the dependency graph. `refs` are store names (the graph edges).
// `Payload` is the per-node data carried through the folds (Unit for raw
// paths, PathStats after enrichment).
struct Unit {};

template <typename Payload>
struct StorePath {
  StoreName name;
  long long size = 0;                 // NAR size in bytes
  std::vector<StoreName> refs;
  Payload payload{};
  std::vector<NixPathSignature> signatures;
};

template <typename Payload>
struct StoreEnv {
  std::unordered_map<StoreName, StorePath<Payload>> paths;
  std::vector<StoreName> roots;       // non-empty in practice
};

struct StoreEnvOptions {
  bool isDerivation = false;
  bool isImpure = false;
  std::optional<std::string> storeURL;
  std::optional<std::string> file;
};

// A newtype wrapper mirroring the Haskell `Installable`.
struct Installable {
  std::string text;
};

// Run the nix CLI to build a raw StoreEnv (payload Unit), then invoke the
// callback with it. Throws std::runtime_error on nix/parse failures. If
// `timing` is non-null and enabled, records per-phase elapsed time. If
// `progress` is non-null, reports startup phase progress.
struct Timing;
struct Progress;
void withStoreEnv(const StoreEnvOptions& opts,
                  const std::vector<Installable>& installables,
                  const std::function<void(const StoreEnv<Unit>&)>& cb,
                  Timing* timing = nullptr, Progress* progress = nullptr);

template <typename A>
const StorePath<A>& seLookup(const StoreEnv<A>& env, const StoreName& n) {
  auto it = env.paths.find(n);
  if (it == env.paths.end())
    throw std::runtime_error("invariant violation, StoreName not found: " +
                             storeNameToText(n));
  return it->second;
}

// All paths in the env (map iteration order).
template <typename A>
std::vector<const StorePath<A>*> seAll(const StoreEnv<A>& env) {
  std::vector<const StorePath<A>*> out;
  out.reserve(env.paths.size());
  for (auto& [_, sp] : env.paths) out.push_back(&sp);
  return out;
}

template <typename A>
std::vector<const StorePath<A>*> seGetRoots(const StoreEnv<A>& env) {
  std::vector<const StorePath<A>*> out;
  out.reserve(env.roots.size());
  for (const auto& r : env.roots) out.push_back(&seLookup(env, r));
  return out;
}

// DFS from `names`, collecting nodes that satisfy `predicate`. The predicate
// gates both inclusion and descent. Used as a reachability reference in tests.
template <typename A>
std::vector<const StorePath<A>*>
seFetchRefs(const StoreEnv<A>& env,
            const std::function<bool(const StoreName&)>& predicate,
            const std::vector<StoreName>& names) {
  std::vector<const StorePath<A>*> acc;
  std::unordered_set<StoreName, std::hash<StoreName>> visited;
  std::function<void(const StoreName&)> go = [&](const StoreName& name) {
    if (visited.count(name)) return;
    if (!predicate(name)) return;
    visited.insert(name);
    const auto& sp = seLookup(env, name);
    acc.push_back(&sp);
    for (const auto& r : sp.refs) go(r);
  };
  for (const auto& n : names) go(n);
  return acc;
}

// Render the dependency graph in graphviz dot format.
std::string storeEnvToDot(const StoreEnv<Unit>& env);

// ---- seBottomUp ------------------------------------------------------------

// A node passed to the seBottomUp callback: the raw node, but with `refs`
// resolved to pointers to already-processed StorePaths (payload type B).
// Pointers are stable for the duration of the call (they point into the
// fold's internal processed map, and unordered_map keeps element addresses
// stable across inserts).
template <typename B, typename A>
struct BottomUpNode {
  StoreName name;
  long long size = 0;
  std::vector<const StorePath<B>*> refs;
  A payload;
  std::vector<NixPathSignature> signatures;
};

// Memoized bottom-up fold over the dependency DAG. `f` is called once per
// node, children before parents, and receives a BottomUpNode whose refs are
// already-folded. Returns a new env carrying payload B.
template <typename A, typename B, typename F>
StoreEnv<B> seBottomUp(const StoreEnv<A>& env, F f);

}  // namespace nix_tree

// ---- template implementation ----------------------------------------------

namespace nix_tree {

template <typename A, typename B, typename F>
StoreEnv<B> seBottomUp(const StoreEnv<A>& env, F f) {
  std::unordered_map<StoreName, StorePath<B>> processed;

  std::function<StorePath<B>*(const StoreName&)> go =
      [&](const StoreName& name) -> StorePath<B>* {
    auto it = processed.find(name);
    if (it != processed.end()) return &it->second;

    const auto& raw = env.paths.at(name);

    BottomUpNode<B, A> node;
    node.name = raw.name;
    node.size = raw.size;
    node.payload = raw.payload;
    node.signatures = raw.signatures;
    node.refs.reserve(raw.refs.size());
    for (const auto& r : raw.refs) {
      node.refs.push_back(go(r));  // pointer into processed, stable
    }

    B newPayload = f(node);

    auto [insIt, inserted] = processed.emplace(name, StorePath<B>{});
    StorePath<B>& result = insIt->second;
    result.name = raw.name;
    result.size = raw.size;
    result.refs = raw.refs;
    result.signatures = raw.signatures;
    result.payload = std::move(newPayload);
    return &result;
  };

  for (const auto& name : env.roots) go(name);
  // Ensure every node is folded (the closure is connected from roots, but be
  // safe against disconnected entries).
  for (const auto& [k, _] : env.paths) go(k);

  StoreEnv<B> out;
  for (auto& [k, v] : processed) out.paths.emplace(k, std::move(v));
  out.roots = env.roots;
  return out;
}

}  // namespace nix_tree

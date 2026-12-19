#pragma once

#include <vector>

#include "nix-tree/StorePath.h"

namespace nix_tree {

// Enriched per-path statistics computed from the raw dependency graph.
struct PathStats {
  long long totalSize = 0;  // closure size: this path + all transitive deps
  long long addedSize = 0;  // cost of having this path on top of all others
  std::vector<StoreName> immediateParents;
  int disambiguationChars = 0;
};

// Sum of narSize over a collection of store paths.
template <typename Iter>
long long calculateRefsSize(Iter begin, Iter end) {
  long long sum = 0;
  for (auto it = begin; it != end; ++it) sum += (*it)->size;
  return sum;
}

// Enrich a raw env with PathStats. If `timing` is non-null and enabled,
// records elapsed time for the stats and added-size passes. If
// `progress` is non-null, reports per-pass item progress.
struct Timing;
struct Progress;
StoreEnv<PathStats> calculatePathStats(const StoreEnv<Unit>& env,
                                       Timing* timing = nullptr,
                                       Progress* progress = nullptr);

// Routes borrow paths from env and are ordered from root to target.
using Route = std::vector<const StorePath<PathStats>*>;
inline constexpr int maxDependencyRoutes = 10'000;
std::vector<Route> whyDepends(const StoreEnv<PathStats>& env,
                              const StoreName& name);
Route shortestPathTo(const StoreEnv<PathStats>& env, const StoreName& name);

}  // namespace nix_tree

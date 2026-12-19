#include <catch2/catch_test_macros.hpp>
#include <random>

#include "nix-tree/PathStats.h"

using namespace nix_tree;

namespace {
StoreName key(int i) {
  return {{}, std::to_string(i) + "-pkg" + std::to_string(i)};
}

void add(StoreEnv<Unit>& env, int id, std::vector<int> children) {
  auto& path = env.paths[key(id)];
  path.name = key(id);
  path.size = id + 1;
  for (auto child : children) path.refs.push_back(key(child));
}
}  // namespace

TEST_CASE("closure and added sizes match independent reachability traversals") {
  std::mt19937 rng(8731);
  for (int trial = 0; trial < 200; ++trial) {
    StoreEnv<Unit> env;
    int n = 1 + rng() % 25;
    env.roots = {key(0), key(n / 2)};
    for (int i = 0; i < n; ++i) {
      std::vector<int> children;
      for (int j = trial % 2 ? 0 : i + 1; j < n; ++j)
        if (rng() % 7 == 0) children.push_back(j);
      add(env, i, children);
    }
    auto sum = [&](const std::vector<StoreName>& roots, int skip) {
      auto paths = seFetchRefs<Unit>(
          env, [&](const StoreName& k) { return k != key(skip); }, roots);
      return calculateRefsSize(paths.begin(), paths.end());
    };
    auto result = calculatePathStats(env);
    auto total = sum(env.roots, -1);
    for (int i = 0; i < n; ++i) {
      CAPTURE(trial, i);
      const auto& stats = result.paths.at(key(i)).payload;
      REQUIRE(stats.totalSize == sum({key(i)}, -1));
      REQUIRE(stats.addedSize == total - sum(env.roots, i));
    }
  }
}

TEST_CASE("routes retain root order and handle cycles and unreachable nodes") {
  StoreEnv<Unit> env;
  env.roots = {key(0), key(3)};
  add(env, 0, {1});
  add(env, 1, {0, 2});
  add(env, 2, {});
  add(env, 3, {2});
  add(env, 4, {2});
  auto result = calculatePathStats(env);
  auto node = [&](int i) { return &result.paths.at(key(i)); };
  auto routes = whyDepends(result, key(2));
  REQUIRE(routes.size() == 2);
  REQUIRE(routes[0] == Route{node(0), node(1), node(2)});
  REQUIRE(routes[1] == Route{node(3), node(2)});
  REQUIRE(shortestPathTo(result, key(2)) == routes[1]);
  REQUIRE(shortestPathTo(result, key(4)).empty());
  REQUIRE(whyDepends(result, key(4)).empty());
  REQUIRE(storeEnvToDot(env) ==
          "strict digraph {\n"
          "  \"pkg0\" -> \"pkg1\";\n"
          "  \"pkg1\" -> \"pkg0\";\n"
          "  \"pkg1\" -> \"pkg2\";\n"
          "  \"pkg3\" -> \"pkg2\";\n"
          "}\n");
}

TEST_CASE("why-depends stops after 10000 complete routes") {
  StoreEnv<Unit> env;
  env.roots = {key(0)};
  for (int i = 0; i < 18; ++i) {
    add(env, 3 * i, {3 * i + 1, 3 * i + 2});
    add(env, 3 * i + 1, {3 * i + 3});
    add(env, 3 * i + 2, {3 * i + 3});
  }
  add(env, 54, {});
  auto result = calculatePathStats(env);
  auto routes = whyDepends(result, key(54));
  REQUIRE(routes.size() == 10000);
  REQUIRE(routes.back().size() == 37);
  REQUIRE(routes.back().back()->name == key(54));
}

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "nix-tree/Web.h"

using namespace nix_tree;

namespace {
nlohmann::json readGraph(const std::string& html) {
  const std::string marker = "<script type=\"application/json\" id=\"graph\">";
  const auto start = html.find(marker);
  REQUIRE(start != std::string::npos);
  const auto first = start + marker.size();
  const auto last = html.find("</script>", first);
  REQUIRE(last != std::string::npos);
  return nlohmann::json::parse(html.substr(first, last - first));
}
}  // namespace

TEST_CASE(
    "web snapshot preserves IDs, multiple roots and shared dependencies") {
  const NixStore store{false, "/test/store"};
  const StoreName a{store, "ab-foo"}, b{store, "ba-foo"}, c{store, "cc-bar"};
  StoreEnv<Unit> env;
  env.roots = {b, a};
  env.paths[a] = {a, 12, {c}, {}, {}};
  env.paths[b] = {b, 7, {c}, {}, {}};
  env.paths[c] = {c, 10, {}, {}, {}};
  const auto stats = calculatePathStats(env);
  auto served = webPage(stats, false);
  auto standalone = webPage(stats, true);
  const auto graph = readGraph(served);
  REQUIRE(graph == readGraph(standalone));
  REQUIRE(graph["roots"] == nlohmann::json::array({1, 0}));
  const auto& nodes = graph["nodes"];
  REQUIRE(nodes.size() == 3);
  REQUIRE(nodes[0]["prefix"] == "ab");
  REQUIRE(nodes[1]["prefix"] == "ba");
  REQUIRE(nodes[2]["prefix"] == "");
  REQUIRE(nodes[0]["path"] == "/test/store/ab-foo");
  REQUIRE(nodes[0]["refs"] == nodes[1]["refs"]);
  REQUIRE(nodes[0]["refs"][0] == 2);
  REQUIRE(nodes[1]["nar"] == 7);
  REQUIRE(nodes[1]["added"] == 7);
  REQUIRE(nodes[1]["closure"] == 17);
  REQUIRE(standalone.find("<script src=") == std::string::npos);
  REQUIRE(standalone.find("rel=\"stylesheet\"") == std::string::npos);
  REQUIRE(standalone.find("<style>") != std::string::npos);
  REQUIRE(served.find("src=\"/app.js\"") != std::string::npos);
  REQUIRE(served.find("href=\"/style.css\"") != std::string::npos);
}

TEST_CASE("snapshot data cannot close the JSON element or leak signatures") {
  const std::string key = "test</script><b>key</b>";
  StoreName root{{}, "aa-test"};
  StoreEnv<Unit> env;
  env.roots.push_back(root);
  env.paths[root] = {root, 25, {}, {}, {{key, "signature-payload"}}};
  const auto stats = calculatePathStats(env);
  for (bool standalone : {false, true}) {
    auto html = webPage(stats, standalone);
    REQUIRE(html.find(key) == std::string::npos);
    REQUIRE(html.find("signature-payload") == std::string::npos);
    REQUIRE(readGraph(html)["nodes"][0]["keys"][0] == key);
  }
  REQUIRE_THROWS_AS(webPage({}, true), std::runtime_error);
}

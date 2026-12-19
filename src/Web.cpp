#include "nix-tree/Web.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

#include "WebAssets.h"

namespace nix_tree {
namespace {

// Stable IDs keep adjacency lists small and distinguish equal package names.
std::string graphData(const StoreEnv<PathStats>& env) {
  using json = nlohmann::json;
  auto paths = seAll(env);
  std::sort(paths.begin(), paths.end(),
            [](auto* a, auto* b) { return a->name < b->name; });
  std::unordered_map<StoreName, size_t> ids;
  ids.reserve(paths.size());
  for (size_t i = 0; i < paths.size(); ++i) ids.emplace(paths[i]->name, i);

  auto indices = [&](const auto& names) {
    std::vector<size_t> result;
    result.reserve(names.size());
    for (const auto& name : names) result.push_back(ids.at(name));
    return result;
  };

  if (env.roots.empty()) throw std::runtime_error("No roots to display");
  // Serialize one path at a time so large closures need no second JSON tree.
  std::string data =
      "{\"roots\":" + json(indices(env.roots)).dump() + ",\"nodes\":[";
  for (auto* p : paths) {
    if (p != paths.front()) data += ',';
    std::vector<std::string> keys;
    for (const auto& signature : p->signatures)
      keys.push_back(signature.keyName);
    json node = {
        {"name", storeNameToShortText(p->name)},
        {"prefix", p->name.name.substr(0, p->payload.disambiguationChars)},
        {"path", storeNameToPath(p->name)},
        {"nar", p->size},
        {"closure", p->payload.totalSize},
        {"added", p->payload.addedSize},
        {"refs", indices(p->refs)},
        {"keys", keys}};
    data += node.dump();
  }
  data += "]}";
  // Even in an inert JSON script tag, a literal closing tag ends the element.
  if (data.find('<') == std::string::npos) return data;
  std::string safe;
  safe.reserve(data.size());
  for (char c : data) {
    if (c == '<')
      safe += "\\u003c";
    else
      safe += c;
  }
  return safe;
}

}  // namespace

std::string webPage(const StoreEnv<PathStats>& env, bool standalone) {
  std::string page(assets::html);
  auto insert = [&](std::string_view marker, const std::string& content) {
    page.replace(page.find(marker), marker.size(), content);
  };
  if (standalone) {
    insert("<link rel=\"stylesheet\" href=\"/style.css\">",
           "<style>" + std::string(assets::css) + "</style>");
    insert("<script src=\"/app.js\"></script>",
           "<script>" + std::string(assets::js) + "</script>");
  }
  insert("<!-- graph data -->", graphData(env));
  return page;
}

}  // namespace nix_tree

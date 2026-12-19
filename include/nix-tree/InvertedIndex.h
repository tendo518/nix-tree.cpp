#pragma once

#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nix_tree {

std::string toLower(const std::string& s);

// Keep each key once per entry. Postings contain compact indices, never
// iterators or pointers that could be invalidated by a move or reallocation.
template <typename A>
struct InvertedIndex {
  struct Entry {
    std::string key, lower;
    A value;
  };
  std::vector<Entry> entries;
  std::unordered_map<std::string, size_t> ids;
  std::unordered_map<std::string, std::vector<size_t>> triples;
};

template <typename A>
void iiInsert(const std::string& txt, const A& val, InvertedIndex<A>& ii) {
  auto [it, inserted] = ii.ids.emplace(txt, ii.entries.size());
  const size_t id = it->second;
  if (!inserted) {
    ii.entries[id].value = val;
    return;
  }
  ii.entries.push_back({txt, toLower(txt), val});
  const auto& lower = ii.entries.back().lower;
  for (size_t i = 0; i + 3 <= lower.size(); ++i) {
    auto& ids = ii.triples[lower.substr(i, 3)];
    if (ids.empty() || ids.back() != id) ids.push_back(id);
  }
}

template <typename A>
InvertedIndex<A> iiFromList(const std::vector<std::pair<std::string, A>>& xs) {
  InvertedIndex<A> ii;
  ii.entries.reserve(xs.size());
  for (const auto& [k, v] : xs) iiInsert(k, v, ii);
  return ii;
}

// Verify only candidates containing the rarest trigram. Short queries
// scan the cached lowercase keys directly.
template <typename A>
std::map<std::string, A> iiSearch(const std::string& txt,
                                  const InvertedIndex<A>& ii) {
  const auto lower = toLower(txt);
  const std::vector<size_t>* candidates = nullptr;
  for (size_t i = 0; i + 3 <= lower.size(); ++i) {
    auto it = ii.triples.find(lower.substr(i, 3));
    if (it == ii.triples.end()) return {};
    if (!candidates || it->second.size() < candidates->size())
      candidates = &it->second;
  }
  std::map<std::string, A> out;
  auto check = [&](const auto& entry) {
    if (entry.lower.find(lower) != std::string::npos)
      out.emplace(entry.key, entry.value);
  };
  if (candidates) {
    for (size_t id : *candidates) check(ii.entries[id]);
  } else {
    for (const auto& entry : ii.entries) check(entry);
  }
  return out;
}

}  // namespace nix_tree

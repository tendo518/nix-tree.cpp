#include <catch2/catch_test_macros.hpp>

#include "nix-tree/InvertedIndex.h"

#include <algorithm>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace {

// Brute-force reference: case-insensitive substring filter.
std::map<std::string, int> bruteForce(const std::string& needle,
                                      const std::map<std::string, int>& hay) {
  std::string low;
  low.reserve(needle.size());
  for (char c : needle) low.push_back(std::tolower(static_cast<unsigned char>(c)));
  std::map<std::string, int> out;
  for (const auto& [k, v] : hay) {
    std::string kl;
    kl.reserve(k.size());
    for (char c : k) kl.push_back(std::tolower(static_cast<unsigned char>(c)));
    if (kl.find(low) != std::string::npos) out.emplace(k, v);
  }
  return out;
}

}  // namespace

TEST_CASE("inverted index matches brute force on fixed cases", "[inverted]") {
  std::map<std::string, int> hay = {
      {"hello", 1}, {"world", 2}, {"help", 3}, {"ello", 4}, {"HELLO", 5},
  };
  std::vector<std::pair<std::string, int>> list(hay.begin(), hay.end());
  auto ii = nix_tree::iiFromList(list);

  for (const char* needle : {"", "h", "he", "ell", "ello", "xyz", "HEL"}) {
    REQUIRE(nix_tree::iiSearch(needle, ii) == bruteForce(needle, hay));
  }
}

TEST_CASE("inverted index matches brute force on random inputs",
          "[inverted][property]") {
  std::mt19937 rng(123456789);
  const std::string alphabet = "abcdefghij0123456789";

  auto randText = [&](std::uniform_int_distribution<int>& len) {
    int n = len(rng);
    std::string s;
    for (int i = 0; i < n; ++i)
      s.push_back(alphabet[std::uniform_int_distribution<int>(
          0, (int)alphabet.size() - 1)(rng)]);
    return s;
  };

  for (int trial = 0; trial < 5000; ++trial) {
    std::uniform_int_distribution<int> hayLen(0, 30);
    std::uniform_int_distribution<int> keyLen(0, 12);
    std::uniform_int_distribution<int> needleLen(0, 5);

    std::map<std::string, int> hay;
    int count = hayLen(rng);
    for (int i = 0; i < count; ++i)
      hay[randText(keyLen)] = i;

    std::vector<std::pair<std::string, int>> list(hay.begin(), hay.end());
    auto ii = nix_tree::iiFromList(list);
    std::string needle = randText(needleLen);

    REQUIRE(nix_tree::iiSearch(needle, ii) == bruteForce(needle, hay));
  }
}

TEST_CASE("repeated trigrams and key updates preserve the last value") {
  nix_tree::InvertedIndex<int> ii;
  nix_tree::iiInsert("aAaAa", 1, ii);
  nix_tree::iiInsert("aAaAa", 2, ii);
  REQUIRE(nix_tree::iiSearch("AAAA", ii).at("aAaAa") == 2);
  REQUIRE(nix_tree::iiSearch("aaaaaa", ii).empty());
}

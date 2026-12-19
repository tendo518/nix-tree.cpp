#include "nix-tree/InvertedIndex.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace nix_tree {

std::string toLower(const std::string& s) {
  std::string out = s;
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return out;
}

}  // namespace nix_tree

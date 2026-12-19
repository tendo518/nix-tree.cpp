#pragma once

#include <string>
#include <utility>
#include <vector>

namespace nix_tree {

// Copy text to the system clipboard. Tries xsel / xclip / wl-copy / pbcopy in
// order (1s timeout each). Returns {} on success, or the list of error
// messages from every attempt on failure.
std::vector<std::string> copy(const std::string& txt);

}  // namespace nix_tree

#pragma once

#include <cstdint>
#include <string>

#include "nix-tree/PathStats.h"

namespace nix_tree {

// Self-contained snapshots can also be opened from file:// without a server.
std::string webPage(const StoreEnv<PathStats>& env, bool standalone);
void serveWeb(const std::string& page, uint16_t port);

}  // namespace nix_tree

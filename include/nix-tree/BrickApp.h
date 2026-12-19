#pragma once

#include "nix-tree/PathStats.h"

#include <string>

namespace nix_tree {

// Keybinding / help text shared between --help and the in-app help modal.
extern const char* helpText;

// Run the interactive TUI over an enriched store env.
void run(const StoreEnv<PathStats>& env);

}  // namespace nix_tree

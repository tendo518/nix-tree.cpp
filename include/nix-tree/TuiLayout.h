#pragma once

#include <string>
#include <string_view>

namespace nix_tree::tui {

constexpr int minWidth = 36;
constexpr int minHeight = 10;

struct Layout {
  int previous = 0;
  int current = 0;
  int preview = 0;
  int rows = 0;
  int details = 0;
  bool stacked = false;
};

// Pane widths exclude the single-column dividers. A single root shares its
// columns with the dependency preview directly below it.
Layout layout(int width, int height, bool focus, bool singleRoot,
              bool havePrevious, bool haveChildren);

std::string prettySize(long long bytes, bool compact = false);
// Nix store names use ASCII. Preserve both package prefix and output/version.
std::string fitName(std::string_view name, int width);
int firstVisible(int selected, int count, int rows);

}  // namespace nix_tree::tui

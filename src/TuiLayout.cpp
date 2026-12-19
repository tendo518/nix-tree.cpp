#include "nix-tree/TuiLayout.h"

#include <algorithm>
#include <cstdio>

namespace nix_tree::tui {

Layout layout(int width, int height, bool focus, bool singleRoot,
              bool havePrevious, bool haveChildren) {
  Layout l;
  l.details = height >= 17 ? 5 : 3;
  // Header, column labels and shortcut bar each take one line.
  l.rows = std::max(1, height - l.details - 3);
  l.current = width;
  if (focus) return l;
  if (singleRoot && haveChildren) {
    l.stacked = true;
    l.preview = width;
  } else if (width >= 78) {
    if (width >= 132 && havePrevious) l.previous = width / 4;
    l.preview = (width - l.previous) * 43 / 100;
    l.current = width - l.preview - 1;
    if (l.previous) l.current -= l.previous + 1;
  }
  return l;
}

std::string prettySize(long long bytes, bool compact) {
  static constexpr const char* units[] = {"B",   "KiB", "MiB", "GiB",
                                          "TiB", "PiB", "EiB"};
  double value = static_cast<double>(bytes);
  int unit = 0;
  while (value >= 1024 && unit < 6) {
    value /= 1024;
    ++unit;
  }
  int decimals = unit == 0 ? 0 : compact ? (value < 10 ? 1 : 0) : 2;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, value);
  std::string result(buf);
  if (decimals) {
    while (result.back() == '0') result.pop_back();
    if (result.back() == '.') result.pop_back();
  }
  if (compact) return result + units[unit][0];
  return result + " " + units[unit];
}

std::string fitName(std::string_view name, int width) {
  if (width <= 0) return {};
  if ((int)name.size() <= width) return std::string(name);
  if (width < 8) return std::string(name.substr(0, width));
  const int suffix = std::min(12, (width - 3) / 3);
  return std::string(name.substr(0, width - suffix - 3)) + "..." +
         std::string(name.substr(name.size() - suffix));
}

int firstVisible(int selected, int count, int rows) {
  return std::clamp(selected - rows / 2, 0, std::max(0, count - rows));
}

}  // namespace nix_tree::tui

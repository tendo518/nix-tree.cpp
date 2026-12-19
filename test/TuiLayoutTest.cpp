#include <catch2/catch_test_macros.hpp>

#include "nix-tree/TuiLayout.h"

using namespace nix_tree::tui;

TEST_CASE("root preview uses full width and focus mode hides side panes") {
  auto top = layout(80, 20, false, true, false, true);
  REQUIRE(top.stacked);
  REQUIRE(top.current == 80);
  REQUIRE(top.preview == 80);
  REQUIRE(top.previous == 0);
  REQUIRE(top.rows - 2 == 10);

  auto wide = layout(160, 30, true, false, true, true);
  REQUIRE(wide.current == 160);
  REQUIRE(wide.preview == 0);
  REQUIRE(wide.previous == 0);
}

TEST_CASE("adaptive columns fit the terminal and preserve the current pane") {
  for (int w = minWidth; w <= 220; ++w) {
    CAPTURE(w);
    auto l = layout(w, minHeight, false, false, true, true);
    REQUIRE(!l.stacked);
    REQUIRE(l.current >= minWidth);
    REQUIRE(l.rows + l.details + 3 == minHeight);
    REQUIRE(l.rows >= 1);
    REQUIRE(l.previous + l.current + l.preview + (l.previous > 0) +
                (l.preview > 0) ==
            w);
    REQUIRE((l.previous > 0) == (w >= 132));
    REQUIRE((l.preview > 0) == (w >= 78));
    REQUIRE(layout(w, 24, false, false, false, true).previous == 0);
  }
}

TEST_CASE("truncated names retain prefix and suffix, and sizes carry units") {
  std::string name = "nix-fetchers-2.35.6";
  REQUIRE(fitName(name, 30) == name);
  REQUIRE(fitName(name, 16) == "nix-fetch...35.6");
  REQUIRE(fitName(name, 0).empty());
  REQUIRE(prettySize(0) == "0 B");
  REQUIRE(prettySize(1023) == "1023 B");
  REQUIRE(prettySize(1536) == "1.5 KiB");
  REQUIRE(prettySize(1536, true) == "1.5K");
  REQUIRE(prettySize(1LL << 40) == "1 TiB");
}

TEST_CASE(
    "scrolling leaves the selected item in view, including the final page") {
  REQUIRE(firstVisible(2, 5, 10) == 0);
  REQUIRE(firstVisible(0, 100, 9) == 0);
  REQUIRE(firstVisible(15, 100, 9) == 11);
  REQUIRE(firstVisible(99, 100, 9) == 91);
}

#include "nix-tree/BrickApp.h"

#include <ncurses.h>

#include <algorithm>
#include <clocale>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "nix-tree/Clipboard.h"
#include "nix-tree/InvertedIndex.h"
#include "nix-tree/PathStats.h"
#include "nix-tree/StorePath.h"
#include "nix-tree/TuiLayout.h"

namespace nix_tree {

using Path = StorePath<PathStats>;

namespace {

// ---- sort order ------------------------------------------------------------

enum class SortOrder { Alphabetical, ClosureSize, AddedSize, NarSize };
constexpr int kSortOrderCount = 4;
SortOrder succCycle(SortOrder s) {
  return static_cast<SortOrder>((static_cast<int>(s) + 1) % kSortOrderCount);
}

bool compareBySortOrder(SortOrder so, const Path* a, const Path* b) {
  if (so == SortOrder::ClosureSize &&
      a->payload.totalSize != b->payload.totalSize)
    return a->payload.totalSize > b->payload.totalSize;
  if (so == SortOrder::AddedSize &&
      a->payload.addedSize != b->payload.addedSize)
    return a->payload.addedSize > b->payload.addedSize;
  if (so == SortOrder::NarSize && a->size != b->size) return a->size > b->size;
  auto left = toLower(storeNameToShortText(a->name));
  auto right = toLower(storeNameToShortText(b->name));
  return left != right ? left < right : a->name < b->name;
}

// ---- pane ------------------------------------------------------------------

struct Pane {
  std::vector<const Path*> items;
  int selected = 0;  // index into items; meaningless if items empty
};

Pane mkList(SortOrder so, Route items, const Path* selected = nullptr) {
  std::sort(items.begin(), items.end(), [so](const Path* a, const Path* b) {
    return compareBySortOrder(so, a, b);
  });
  int index = 0;
  if (selected) {
    auto it = std::find(items.begin(), items.end(), selected);
    if (it != items.end()) index = int(it - items.begin());
  }
  return {std::move(items), index};
}

const Path* paneSelected(const Pane& p) {
  if (p.items.empty()) return nullptr;
  return p.items[std::clamp(p.selected, 0, (int)p.items.size() - 1)];
}

void paneMove(Pane& p, int delta) {
  if (p.items.empty()) return;
  p.selected = std::clamp(p.selected + delta, 0, (int)p.items.size() - 1);
}

// ---- modal -----------------------------------------------------------------

struct WhyDependsModal {
  std::vector<Route> items;  // each non-empty, root-first
  int selected = 0;
  int hscroll = 0;
  bool summary = true;
};

struct SearchModal {
  std::string left;
  std::string right;
  std::vector<const Path*> results;
  int selected = 0;
};

struct NoticeModal {
  std::string title;
  std::string text;
  int scroll = 0;
};

using Modal = std::variant<WhyDependsModal, SearchModal, NoticeModal>;

// ---- app state -------------------------------------------------------------

struct AppEnv {
  const StoreEnv<PathStats>* env;
  InvertedIndex<const Path*> ii;
  Pane prevPane;
  Pane currPane;
  Pane nextPane;
  std::vector<Pane> parents;
  std::optional<Modal> openModal;
  SortOrder sortOrder = SortOrder::ClosureSize;
  bool focus = false;
  std::string message;
};

const Path* lookupPath(const StoreEnv<PathStats>& env, const StoreName& n) {
  return &seLookup(env, n);
}

const Path* selectedPath(const AppEnv& s) {
  const Path* p = paneSelected(s.currPane);
  if (!p) throw std::runtime_error("invariant violation: no selected element");
  return p;
}

Route selectedRoute(const AppEnv& s) {
  Route route;
  for (const auto& pane : s.parents)
    if (auto* p = paneSelected(pane)) route.push_back(p);
  if (auto* p = paneSelected(s.prevPane)) route.push_back(p);
  route.push_back(selectedPath(s));
  return route;
}

Pane childrenOf(const AppEnv& s, const Path* parent,
                const Path* selected = nullptr) {
  Route items;
  items.reserve(parent->refs.size());
  for (const auto& ref : parent->refs) items.push_back(lookupPath(*s.env, ref));
  return mkList(s.sortOrder, std::move(items), selected);
}

void moveLeft(AppEnv& s) {
  if (s.parents.empty()) return;
  s.nextPane = std::move(s.currPane);
  s.currPane = std::move(s.prevPane);
  s.prevPane = std::move(s.parents.back());
  s.parents.pop_back();
}

void moveRight(AppEnv& s) {
  if (s.nextPane.items.empty()) return;
  s.parents.push_back(std::move(s.prevPane));
  s.prevPane = std::move(s.currPane);
  s.currPane = std::move(s.nextPane);
  s.nextPane = childrenOf(s, selectedPath(s));
}

void moveBy(AppEnv& s, int delta) {
  const int old = s.currPane.selected;
  paneMove(s.currPane, delta);
  if (s.currPane.selected != old) s.nextPane = childrenOf(s, selectedPath(s));
}

void sortPanes(AppEnv& s) {
  auto sort = [&](Pane& pane) {
    auto* selected = paneSelected(pane);
    pane = mkList(s.sortOrder, std::move(pane.items), selected);
  };
  sort(s.currPane);
  sort(s.nextPane);
  sort(s.prevPane);
  for (auto& p : s.parents) sort(p);
}

// Rebuild the same stack as repeated moves to the right, sentinel first.
void selectPath(const Route& route, AppEnv& s) {
  if (route.empty() || route == selectedRoute(s)) return;
  s.parents.clear();
  s.prevPane = {};
  s.currPane = mkList(s.sortOrder, seGetRoots(*s.env), route.front());
  for (size_t i = 1; i < route.size(); ++i) {
    s.parents.push_back(std::move(s.prevPane));
    s.prevPane = std::move(s.currPane);
    s.currPane = childrenOf(s, route[i - 1], route[i]);
  }
  s.nextPane = childrenOf(s, selectedPath(s));
}

void showWhyDepends(AppEnv& s) {
  WhyDependsModal m;
  m.items = whyDepends(*s.env, selectedPath(s)->name);
  // Bounded enumeration may stop before reaching either of these routes.
  auto here = selectedRoute(s);
  auto shortest = shortestPathTo(*s.env, selectedPath(s)->name);
  for (const auto* route : {&here, &shortest}) {
    if (!route->empty() &&
        std::find(m.items.begin(), m.items.end(), *route) == m.items.end())
      m.items.push_back(*route);
  }
  std::stable_sort(
      m.items.begin(), m.items.end(),
      [](const Route& a, const Route& b) { return a.size() < b.size(); });
  auto it = std::find(m.items.begin(), m.items.end(), here);
  m.selected = int(it - m.items.begin());
  if (m.items.size() > maxDependencyRoutes) {
    if (m.selected >= maxDependencyRoutes) {
      m.selected = maxDependencyRoutes - 1;
      m.items[m.selected] = std::move(here);
    }
    m.items.resize(maxDependencyRoutes);
  }
  s.openModal = std::move(m);
}

void updateSearch(SearchModal& m, const AppEnv& s) {
  m.results.clear();
  for (const auto& [_, p] : iiSearch(m.left + m.right, s.ii))
    m.results.push_back(p);
  std::sort(m.results.begin(), m.results.end(), [&](auto* a, auto* b) {
    return compareBySortOrder(s.sortOrder, a, b);
  });
  m.selected = 0;
}

// ---- rendering -------------------------------------------------------------

using tui::fitName;
using tui::prettySize;

int termMaxX, termMaxY;
int accent = A_BOLD;

// Reserve the distinguishing hash even when the package name must shrink.
std::string label(const Path* p, int width = 1024) {
  auto name = storeNameToShortText(p->name);
  const int chars = p->payload.disambiguationChars;
  if (!chars) return fitName(name, width);
  auto suffix = " [" + p->name.name.substr(0, chars) + "]";
  if (width < (int)suffix.size() + 8) return fitName(name + suffix, width);
  return fitName(name, width - (int)suffix.size()) + suffix;
}

std::string routeText(const Route& route) {
  std::string out;
  for (auto* p : route) {
    if (!out.empty()) out += " > ";
    out += label(p);
  }
  return out;
}

// Keep short routes intact. On long ones preserve the root and the final
// steps, with their distinguishing hash prefixes. The full route can pan.
std::string routeSummary(const Route& route, int width) {
  const int hops = int(route.size()) - 1;
  std::string out = std::to_string(hops) + (hops == 1 ? " step" : " steps");
  out.resize(std::max<size_t>(9, out.size() + 2), ' ');
  width -= (int)out.size();
  auto full = routeText(route);
  if ((int)full.size() <= width) return out + full;

  const int shown = std::min((int)route.size(), std::max(2, (width + 3) / 16));
  const bool omitted = shown < (int)route.size();
  const std::string gap = !omitted ? " > " : width >= 30 ? " > ... > " : " >> ";
  int available = width - 3 * (shown - 1);
  if (omitted) available -= int(gap.size()) - 3;
  for (int i = 0; i < shown; ++i) {
    if (i) out += i == 1 ? gap : " > ";
    auto* p = i == 0 ? route.front() : route[route.size() - shown + i];
    auto part = label(p, available / (shown - i));
    out += part;
    available -= int(part.size());
  }
  return out;
}

tui::Layout screenLayout(const AppEnv& s) {
  return tui::layout(termMaxX, termMaxY, s.focus,
                     s.parents.empty() && s.currPane.items.size() == 1,
                     s.prevPane.items.size() > 1, !s.nextPane.items.empty());
}

void put(int y, int x, int width, std::string_view text, int style = A_NORMAL) {
  if (width <= 0 || text.empty()) return;
  attrset(style);
  mvaddnstr(y, x, text.data(), std::min(width, (int)text.size()));
  attrset(A_NORMAL);
}

void fill(int y, int x, int width, int style) {
  attrset(style);
  mvhline(y, x, ' ', width);
  attrset(A_NORMAL);
}

std::string position(int index, int count) {
  return std::to_string(count ? index + 1 : 0) + "/" + std::to_string(count);
}

// A fixed column layout for the whole pane keeps decimal values and units
// aligned. In a narrow pane the one visible metric follows the sort order.
enum class Metric { Closure, Added, Nar, Deps };
struct Column {
  Metric metric;
  const char* title;
  int width;
  SortOrder order;
};

std::vector<Column> columns(int width, SortOrder order) {
  const Column closure{Metric::Closure, "Closure", 12, SortOrder::ClosureSize};
  const Column added{Metric::Added, "Added", 12, SortOrder::AddedSize};
  const Column nar{Metric::Nar, "NAR", 12, SortOrder::NarSize};
  const Column deps{Metric::Deps, "Deps", 7, SortOrder::Alphabetical};
  if (width >= 72) return {closure, added, nar, deps};
  if (width >= 60) return {closure, added, nar};
  if (width >= 48) return {closure, order == SortOrder::NarSize ? nar : added};
  if (order == SortOrder::AddedSize) return {added};
  if (order == SortOrder::NarSize) return {nar};
  return {closure};
}

std::string cell(const Path* p, Metric m) {
  switch (m) {
    case Metric::Closure:
      return prettySize(p->payload.totalSize);
    case Metric::Added:
      return prettySize(p->payload.addedSize);
    case Metric::Nar:
      return prettySize(p->size);
    case Metric::Deps:
      return std::to_string(p->refs.size());
  }
  return {};
}

enum class Role { Previous, Current, Preview };

void drawTable(const Route& items, int selected, int y, int x, int width,
               int rows, Role role, std::string title, SortOrder order) {
  const bool current = role == Role::Current;
  const auto cols = columns(width, order);
  int nameW = width - 1;
  for (auto col : cols) nameW -= col.width;
  int start = tui::firstVisible(selected, (int)items.size(), rows);
  const int header = current ? accent : A_BOLD;
  put(y, x + 1, nameW - 1, title,
      header | (order == SortOrder::Alphabetical ? A_UNDERLINE : 0));
  int right = x + nameW;
  for (auto col : cols) {
    right += col.width;
    const int style = col.metric != Metric::Deps && order == col.order
                          ? accent | A_UNDERLINE
                          : A_BOLD;
    put(y, right - (int)std::strlen(col.title), col.width, col.title, style);
  }
  if (items.empty()) put(y + 1, x + 2, width - 3, "No dependencies");
  for (int row = 0; row < rows && row + start < (int)items.size(); ++row) {
    int line = y + 1 + row;
    auto* p = items[row + start];
    bool active = row + start == selected && role != Role::Preview;
    int style = active ? (current ? A_REVERSE | A_BOLD : A_BOLD) : A_NORMAL;
    if (active && current) fill(line, x, width, style);
    if (active ||
        (role == Role::Preview && selected > 0 && row + start == selected))
      put(line, x, 1, ">", style);
    put(line, x + 2, nameW - 2, label(p, nameW - 2), style);
    right = x + nameW;
    for (const auto col : cols) {
      right += col.width;
      auto value = cell(p, col.metric);
      put(line, right - (int)value.size(), col.width, value, style);
    }
  }
}

std::string sizeSummary(const Path* p, int width) {
  for (bool compact : {false, true}) {
    std::string text = "Closure " + prettySize(p->payload.totalSize, compact) +
                       "   Added " + prettySize(p->payload.addedSize, compact) +
                       "   NAR " + prettySize(p->size, compact);
    if ((int)text.size() <= width) return text;
  }
  return "Clos " + prettySize(p->payload.totalSize, true) + " Added " +
         prettySize(p->payload.addedSize, true) + " NAR " +
         prettySize(p->size, true);
}

std::string signatureKeys(const Path* p) {
  std::string text;
  for (const auto& sig : p->signatures) {
    if (!text.empty()) text += ", ";
    text += sig.keyName;
  }
  return text.empty() ? "None" : text;
}

void drawDetails(const AppEnv& s, int y, int rows) {
  const auto* p = selectedPath(s);
  int width = termMaxX - 2;
  mvhline(y, 0, ACS_HLINE, termMaxX);
  auto deps =
      std::to_string(p->refs.size()) + (p->refs.size() == 1 ? " dep" : " deps");
  const auto signature =
      p->signatures.empty() ? "No signatures"
      : p->signatures.size() == 1
          ? "1 signature"
          : std::to_string(p->signatures.size()) + " signatures";
  if (signature.size() + deps.size() + label(p).size() + 6 <= (size_t)width)
    deps = signature + "   " + deps;
  int nameW = width - (int)deps.size() - 2;
  put(y + 1, 1, nameW, label(p, nameW), accent);
  put(y + 1, termMaxX - 1 - (int)deps.size(), width, deps);
  put(y + 2, 1, width, sizeSummary(p, width));
  if (rows < 5) return;
  const auto& parents = p->payload.immediateParents;
  std::string usedBy = "Used by (" + std::to_string(parents.size()) + ")  ";
  if (parents.empty()) usedBy += "Root";
  for (size_t i = 0; i < parents.size(); ++i) {
    auto item = label(lookupPath(*s.env, parents[i]));
    auto remaining = parents.size() - i;
    auto more = "  +" + std::to_string(remaining) + " more";
    int reserve = remaining == 1 ? 0 : (int)more.size();
    if ((int)(usedBy.size() + item.size()) + (i ? 2 : 0) + reserve > width) {
      if (i == 0) usedBy += fitName(item, width - (int)usedBy.size() - reserve);
      if (i != 0)
        usedBy += more;
      else if (remaining > 1)
        usedBy += "  +" + std::to_string(remaining - 1) + " more";
      break;
    }
    if (i) usedBy += ", ";
    usedBy += item;
  }
  put(y + 3, 1, width, usedBy);
  auto path = storeNameToPath(p->name);
  auto signedBy = "Key  " + signatureKeys(p);
  if ((int)(path.size() + signedBy.size() + 4) <= width)
    path += "    " + signedBy;
  put(y + 4, 1, width, fitName(path, width));
}

void drawStatus(const AppEnv& s) {
  std::string order = s.sortOrder == SortOrder::ClosureSize ? "Closure"
                      : s.sortOrder == SortOrder::AddedSize ? "Added"
                      : s.sortOrder == SortOrder::NarSize   ? "NAR"
                                                            : "Name";
  std::string view = s.focus ? "Auto" : "Focus";
  std::string status = " s Sort [" + order + "]  v " + view +
                       "  / Search  w Why  i Info  y Copy  ? Help  q Quit";
  if ((int)status.size() >= termMaxX)
    status = " s " + order + "  v " + view +
             "  / Find  w Why  i Info  ? Help  q Quit";
  if ((int)status.size() >= termMaxX)
    status = " s " + order + "  v " + view + "  / Find  ?  q";
  if (!s.message.empty()) status = " " + s.message;
  fill(termMaxY - 1, 0, termMaxX, A_REVERSE);
  put(termMaxY - 1, 0, termMaxX - 1, status, A_REVERSE);
}

int dialogWidth() { return std::min(termMaxX - 6, 104); }
int dialogRows() { return std::max(1, termMaxY - 4); }

struct Dialog {
  int x;
  int y;
  int width;
  int height;
};

Dialog drawDialog(std::string title, int requested, std::string hints) {
  const int width = dialogWidth();
  const int rows = std::clamp(requested, 3, dialogRows());
  const int y = (termMaxY - rows) / 2;
  const int x = (termMaxX - width) / 2;
  for (int i = 0; i < rows; ++i) {
    fill(y + i, x - 1, width + 2, A_NORMAL);
    mvaddch(y + i, x - 2, ACS_VLINE);
    mvaddch(y + i, x + width + 1, ACS_VLINE);
  }
  for (int line : {y - 1, y + rows}) mvhline(line, x - 2, ACS_HLINE, width + 4);
  mvaddch(y - 1, x - 2, ACS_ULCORNER);
  mvaddch(y - 1, x + width + 1, ACS_URCORNER);
  mvaddch(y + rows, x - 2, ACS_LLCORNER);
  mvaddch(y + rows, x + width + 1, ACS_LRCORNER);
  put(y - 1, x, width, " " + title + " ", accent);
  if ((int)hints.size() + 2 > width)
    hints =
        hints.starts_with("v ") ? "v View  Enter Go  Esc Close" : "Esc close";
  put(y + rows, x, width, " " + hints + " ", A_BOLD);
  return {x, y, width, rows};
}

std::vector<std::string> noticeLines(const NoticeModal& notice) {
  std::istringstream input(notice.text);
  std::vector<std::string> lines;
  std::string line;
  const size_t width = std::max(1, dialogWidth());
  while (std::getline(input, line)) {
    std::string_view rest(line);
    while (rest.size() > width) {
      size_t split = rest.rfind(' ', width);
      if (split == std::string_view::npos || split == 0) split = width;
      lines.emplace_back(rest.substr(0, split));
      rest.remove_prefix(split);
      while (rest.starts_with(' ')) rest.remove_prefix(1);
    }
    lines.emplace_back(rest);
  }
  return lines;
}

void drawModal(const NoticeModal& m, SortOrder) {
  auto lines = noticeLines(m);
  int first = std::min(m.scroll, std::max(0, (int)lines.size() - dialogRows()));
  auto title = m.title;
  if ((int)lines.size() > dialogRows())
    title += " " + std::to_string(first + 1) + "-" +
             std::to_string(first + dialogRows()) + "/" +
             std::to_string(lines.size());
  auto d = drawDialog(title, (int)lines.size(), "Up/Down scroll   Esc close");
  for (int i = 0; i < d.height && first + i < (int)lines.size(); ++i)
    put(d.y + i, d.x, d.width, lines[first + i]);
}

void drawModal(const WhyDependsModal& m, SortOrder) {
  int count = (int)m.items.size();
  auto title = "Why depends  " + position(m.selected, count);
  if (count >= maxDependencyRoutes) title += "+";
  auto d = drawDialog(
      title, count,
      m.summary ? "v Full routes   Enter follow   Esc close"
                : "v Summary   Left/Right scroll   Enter follow   Esc close");
  if (!count) put(d.y, d.x, d.width, "No routes found");
  int first = tui::firstVisible(m.selected, count, d.height);
  for (int i = 0; i < d.height && i + first < count; ++i) {
    const auto& route = m.items[i + first];
    std::string line;
    if (m.summary) {
      line = routeSummary(route, d.width);
    } else {
      auto text = routeText(route);
      int offset =
          std::clamp(m.hscroll, 0, std::max(0, (int)text.size() - d.width));
      line = text.substr(offset, d.width);
      if (offset) line.front() = '<';
      if (offset + d.width < (int)text.size()) line.back() = '>';
    }
    int style = i + first == m.selected ? A_REVERSE : A_NORMAL;
    fill(d.y + i, d.x, d.width, style);
    put(d.y + i, d.x, d.width, line, style);
  }
}

void drawModal(const SearchModal& m, SortOrder order) {
  int count = (int)m.results.size();
  auto d = drawDialog("Search  " + position(m.selected, count), count + 2,
                      "Up/Down select   Enter follow   Esc close");
  int offset = std::max(0, (int)m.left.size() - d.width + 3);
  put(d.y, d.x, d.width, "/ " + m.left.substr(offset) + "|" + m.right, accent);
  if (!count) {
    put(d.y + 2, d.x, d.width, "No matches");
    return;
  }
  drawTable(m.results, m.selected, d.y + 1, d.x, d.width, d.height - 2,
            Role::Current, "Package", order);
}

void renderScreen(const AppEnv& s) {
  getmaxyx(stdscr, termMaxY, termMaxX);
  erase();
  if (termMaxY < tui::minHeight || termMaxX < tui::minWidth) {
    put(0, 0, termMaxX - 1, "Resize to 36x10 or larger");
    refresh();
    return;
  }
  auto l = screenLayout(s);
  auto trail = routeText(selectedRoute(s));
  std::string count = std::to_string(s.env->paths.size()) +
                      (s.env->paths.size() == 1 ? " path" : " paths");
  put(0, 1, 9, "nix-tree", accent);
  int trailWidth = termMaxX - 14 - (int)count.size();
  if ((int)trail.size() > trailWidth)
    trail = "..." + trail.substr(trail.size() - trailWidth + 3);
  put(0, 11, trailWidth, trail, A_BOLD);
  put(0, termMaxX - 1 - (int)count.size(), termMaxX, count);
  int x = 0;
  if (l.previous) {
    drawTable(s.prevPane.items, s.prevPane.selected, 1, 0, l.previous, l.rows,
              Role::Previous, "Previous", s.sortOrder);
    mvvline(1, l.previous, ACS_VLINE, l.rows + 1);
    x = l.previous + 1;
  }
  std::string current = s.parents.empty() ? "Roots " : "Current ";
  current += position(s.currPane.selected, (int)s.currPane.items.size());
  drawTable(s.currPane.items, s.currPane.selected, 1, x, l.current,
            l.stacked ? 1 : l.rows, Role::Current, current, s.sortOrder);
  if (l.preview) {
    int y = l.stacked ? 3 : 1;
    int left = l.stacked ? 0 : x + l.current + 1;
    if (!l.stacked) mvvline(1, left - 1, ACS_VLINE, l.rows + 1);
    std::string title =
        "Dependencies (" + std::to_string(s.nextPane.items.size()) + ")";
    if (l.stacked && termMaxX >= 80 && title.size() <= 18)
      title += "  Enter to browse";
    drawTable(s.nextPane.items, s.nextPane.selected, y, left, l.preview,
              l.rows - (y - 1), Role::Preview, title, s.sortOrder);
  }
  drawDetails(s, termMaxY - 1 - l.details, l.details);
  drawStatus(s);
  if (s.openModal)
    std::visit([&](const auto& m) { drawModal(m, s.sortOrder); }, *s.openModal);
  refresh();
}

void showInfo(AppEnv& s) {
  auto* p = selectedPath(s);
  std::string text = storeNameToPath(p->name) + "\n\n" + "Closure  " +
                     prettySize(p->payload.totalSize) + "\n" + "Added    " +
                     prettySize(p->payload.addedSize) + "\n" + "NAR      " +
                     prettySize(p->size) + "\n" + "Signature keys  " +
                     signatureKeys(p) + "\n" + "Dependencies    " +
                     std::to_string(p->refs.size()) + "\n\n";
  auto& parents = p->payload.immediateParents;
  text += "Used by (" + std::to_string(parents.size()) + ")\n";
  std::vector<std::string> names;
  for (const auto& parent : parents)
    names.push_back(label(lookupPath(*s.env, parent)));
  std::sort(names.begin(), names.end());
  for (auto& name : names) text += name + "\n";
  s.openModal = NoticeModal{"Path details", std::move(text)};
}

// ---- clipboard -------------------------------------------------------------

std::optional<NoticeModal> yankToClipboard(const StoreName& p) {
  auto errs = copy(storeNameToPath(p));
  if (errs.empty()) return std::nullopt;
  std::string body = "Cannot copy to clipboard: \n";
  for (auto& e : errs) body += "  " + e + "\n";
  body += "Install wl-clipboard, xclip or xsel, or use pbcopy on macOS.";
  return NoticeModal{"Error", body};
}

// ---- input handling --------------------------------------------------------

bool isAllowedSearchChar(int c) {
  if (c <= 0 || c > 127) return false;
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || std::strchr("+-.=?_", c);
}

// Returns true if the app should keep running.
bool handleEvent(AppEnv& s, int c) {
  s.message.clear();
  auto& modal = s.openModal;
  if (!modal) {
    if (c == 'q' || c == 27) return false;  // q or Esc
    if (c == '?') {
      modal = NoticeModal{"Help", helpText};
    } else if (c == 'w') {
      showWhyDepends(s);
    } else if (c == '/') {
      if (s.ii.entries.empty()) {
        for (const auto& [key, path] : s.env->paths)
          iiInsert(storeNameToText(key), &path, s.ii);
      }
      modal = SearchModal{};
      updateSearch(std::get<SearchModal>(*modal), s);
    } else if (c == 'i') {
      showInfo(s);
    } else if (c == 'v') {
      s.focus = !s.focus;
    } else if (c == 'y') {
      if (auto n = yankToClipboard(selectedPath(s)->name))
        modal = *n;
      else
        s.message = "Store path copied";
    } else if (c == 's') {
      s.sortOrder = succCycle(s.sortOrder);
      sortPanes(s);
    } else if (c == 'h' || c == KEY_LEFT) {
      moveLeft(s);
    } else if (c == 'l' || c == KEY_RIGHT || c == '\n' || c == KEY_ENTER) {
      moveRight(s);
    } else if (c == 'j' || c == KEY_DOWN || c == '\t') {
      moveBy(s, 1);
    } else if (c == 'k' || c == KEY_UP) {
      moveBy(s, -1);
    } else if (c == KEY_PPAGE || c == KEY_NPAGE || c == KEY_HOME ||
               c == KEY_END) {
      int step = screenLayout(s).rows;
      if (c == KEY_HOME || c == KEY_END) step = (int)s.currPane.items.size();
      moveBy(s, c == KEY_HOME || c == KEY_PPAGE ? -step : step);
    }
    return true;
  }

  // Modal handling.
  if (auto* m = std::get_if<NoticeModal>(&*modal)) {
    if (c == 'q' || c == 27 || c == '\n' || c == KEY_ENTER) {
      modal.reset();
      return true;
    }
    int page = dialogRows();
    int last = std::max(0, (int)noticeLines(*m).size() - page);
    if (c == 'j' || c == KEY_DOWN)
      ++m->scroll;
    else if (c == 'k' || c == KEY_UP)
      --m->scroll;
    else if (c == KEY_HOME)
      m->scroll = 0;
    else if (c == KEY_END)
      m->scroll = last;
    else if (c == KEY_PPAGE)
      m->scroll -= page;
    else if (c == KEY_NPAGE)
      m->scroll += page;
    m->scroll = std::clamp(m->scroll, 0, last);
    return true;
  }
  if (std::holds_alternative<WhyDependsModal>(*modal)) {
    auto& m = std::get<WhyDependsModal>(*modal);
    int page = dialogRows();
    int width = dialogWidth();
    auto maxScroll = [&] {
      if (m.items.empty()) return 0;
      return std::max(0, (int)routeText(m.items[m.selected]).size() - width);
    };
    if (c == 'q' || c == 27) {
      modal.reset();
    } else if (c == 'v') {
      m.summary = !m.summary;
      m.hscroll = 0;
    } else if (c == 'h' || c == KEY_LEFT) {
      if (m.summary)
        m.summary = false;
      else
        m.hscroll = std::max(0, std::min(m.hscroll, maxScroll()) - 5);
    } else if (c == 'l' || c == KEY_RIGHT) {
      if (m.summary)
        m.summary = false;
      else
        m.hscroll = std::min(maxScroll(), m.hscroll + 5);
    } else if (c == 'j' || c == KEY_DOWN || c == '\t') {
      if (!m.items.empty())
        m.selected = std::clamp(m.selected + 1, 0, (int)m.items.size() - 1);
    } else if (c == 'k' || c == KEY_UP) {
      m.selected =
          std::clamp(m.selected - 1, 0, std::max(0, (int)m.items.size() - 1));
    } else if (c == KEY_HOME) {
      m.summary = false;
      m.hscroll = 0;
    } else if (c == KEY_END) {
      m.summary = false;
      m.hscroll = maxScroll();
    } else if (c == KEY_PPAGE) {
      m.selected = std::clamp(m.selected - page, 0,
                              std::max(0, (int)m.items.size() - 1));
    } else if (c == KEY_NPAGE) {
      if (!m.items.empty())
        m.selected = std::clamp(m.selected + page, 0, (int)m.items.size() - 1);
    } else if (c == '\n' || c == KEY_ENTER) {
      Route route;
      if (!m.items.empty()) route = std::move(m.items[m.selected]);
      modal.reset();
      selectPath(route, s);
    }
    return true;
  }
  if (std::holds_alternative<SearchModal>(*modal)) {
    auto& m = std::get<SearchModal>(*modal);
    if (c == 27) {  // Esc
      modal.reset();
    } else if (c == KEY_DOWN || c == '\t' || c == KEY_UP || c == KEY_PPAGE ||
               c == KEY_NPAGE || c == KEY_HOME || c == KEY_END) {
      int step = 1;
      if (c == KEY_NPAGE || c == KEY_PPAGE)
        step = std::max(1, dialogRows() - 2);
      if (c == KEY_HOME || c == KEY_END) step = (int)m.results.size();
      if (c == KEY_UP || c == KEY_PPAGE || c == KEY_HOME) step = -step;
      m.selected = std::clamp(m.selected + step, 0,
                              std::max(0, (int)m.results.size() - 1));
    } else if (c == KEY_LEFT) {
      if (!m.left.empty()) {
        m.right = m.left.back() + m.right;
        m.left.pop_back();
      }
    } else if (c == KEY_RIGHT) {
      if (!m.right.empty()) {
        m.left += m.right.front();
        m.right.erase(0, 1);
      }
    } else if (isAllowedSearchChar(c)) {
      m.left += (char)c;
      updateSearch(m, s);
    } else if (c == KEY_BACKSPACE || c == 127 || c == 8) {
      if (!m.left.empty()) m.left.pop_back();
      updateSearch(m, s);
    } else if ((c == '\n' || c == KEY_ENTER) && !m.results.empty()) {
      auto route = shortestPathTo(*s.env, m.results[m.selected]->name);
      modal.reset();
      selectPath(route, s);
    }
    return true;
  }
  return true;
}

}  // namespace

const char* helpText =
    "hjkl / arrows  Navigate\n"
    "Enter          Open selection\n"
    "PgUp / PgDn    Move a page\n"
    "Home / End     First / last\n"
    "v              Focus / auto\n"
    "s              Cycle sort\n"
    "/              Search\n"
    "w              Show routes\n"
    "i              Path details\n"
    "y              Copy path\n"
    "?              Show help\n"
    "q / Esc        Quit or close\n"
    "\n"
    "Search: edit with Left/Right, select with Up/Down, cancel with Esc.\n"
    "Routes: v toggles full routes, Left/Right scroll, Enter follows.\n"
    "\n"
    "Closure   This path and all its dependencies\n"
    "Added     Bytes lost when removing this path from the graph\n"
    "NAR       This path alone\n";

void run(const StoreEnv<PathStats>& env) {
  AppEnv s;
  s.env = &env;
  s.currPane = mkList(s.sortOrder, seGetRoots(env));
  s.nextPane = childrenOf(s, selectedPath(s));

  std::setlocale(LC_CTYPE, "");
  initscr();
  noecho();
  cbreak();
  keypad(stdscr, TRUE);
#ifdef NCURSES_VERSION
  if (!std::getenv("ESCDELAY")) set_escdelay(50);
#endif
  curs_set(0);
  if (!std::getenv("NO_COLOR") && has_colors() && start_color() == OK &&
      use_default_colors() == OK && init_pair(1, COLOR_CYAN, -1) == OK)
    accent = A_BOLD | COLOR_PAIR(1);

  try {
    while (true) {
      renderScreen(s);
      int c = getch();
      if (c == ERR || !handleEvent(s, c)) break;
    }
  } catch (...) {
    endwin();
    throw;
  }

  endwin();
}

}  // namespace nix_tree

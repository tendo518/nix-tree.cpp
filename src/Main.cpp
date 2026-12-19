#include <unistd.h>

#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "nix-tree/PathStats.h"
#include "nix-tree/Progress.h"
#include "nix-tree/StorePath.h"
#include "nix-tree/Timing.h"
#include "nix-tree/Tui.h"
#include "nix-tree/Web.h"

#ifndef NIX_TREE_VERSION
#define NIX_TREE_VERSION "0.0.0"
#endif

namespace {

namespace fs = std::filesystem;

struct Opts {
  std::vector<nix_tree::Installable> installables;
  std::optional<std::string> store;
  std::optional<std::string> file;
  bool version = false;
  bool derivation = false;
  bool impure = false;
  bool dot = false;
  bool web = false;
  bool html = false;
  std::optional<uint16_t> port;
  bool timing = false;
};

void printHelp() {
  std::cout
      << "Usage: nix-tree [INSTALLABLE ...] [--store STORE] [--file FILE] "
         "[--version] "
         "[--derivation] [--impure] [--dot | --web [--port PORT] | --html] "
         "[--timing]\n\n"
         "  Browse Nix dependencies in a terminal or web browser.\n\n"
         "Available options:\n"
         "  INSTALLABLE              A store path or a flake reference.\n"
         "                           Defaults to available user and Home Manager\n"
         "                           profiles and the current system.\n"
         "  --store STORE            The URL of the Nix store, e.g. \"daemon\" "
         "or "
         "\"https://cache.nixos.org\"\n"
         "                           See \"nix help-stores\" for supported "
         "store "
         "types and settings.\n"
         "  --file FILE              Interpret installables as attribute paths "
         "relative to the Nix expression stored in file.\n"
         "  --version                Show the nix-tree version\n"
         "  --derivation             Operate on the store derivation rather "
         "than "
         "its outputs\n"
         "  --impure                 Allow access to mutable paths and "
         "repositories\n"
         "  --dot                    Print the dependency graph in dot format\n"
         "  --web                    Serve a read-only browser view on "
         "127.0.0.1\n"
         "  --port PORT              Web port (0 or omitted picks a free "
         "port)\n"
         "  --html                   Write an offline interactive HTML file to "
         "stdout\n"
         "  --timing                 Print timing breakdown to stderr\n"
         "  -h,--help                Show this help text\n\n"
      << nix_tree::helpText;
}

bool isValidRoot(const std::string& path) {
  std::error_code ec;
  if (!fs::is_directory(path, ec)) return false;
  // Must be a symlink (presumably to the nix store); otherwise nix treats it
  // as a flake.
  return fs::is_symlink(path, ec);
}

std::optional<std::string> envOr(const char* name,
                                 const std::optional<std::string>& def) {
  const char* v = std::getenv(name);
  if (v) return std::string(v);
  return def;
}

std::vector<nix_tree::Installable> defaultRoots() {
  std::string home = envOr("HOME", "").value_or("");
  std::string xdgState = envOr("XDG_STATE_HOME", std::optional<std::string>{})
                             .value_or(home + "/.local/state");
  std::vector<std::string> candidates = {
      home + "/.nix-profile",
      xdgState + "/nix/profile",
      xdgState + "/nix/profiles/home-manager",
      "/var/run/current-system",
  };
  std::vector<nix_tree::Installable> roots;
  for (auto& c : candidates)
    if (isValidRoot(c)) roots.push_back({c});
  return roots;
}

// A startup progress indicator drawn on stderr. Animate a spinner during
// indeterminate phases (nix CLI calls) and a 0..total bar during the
// determinate stats sweep, then clear the line before the TUI takes over.
class ProgressBar {
 public:
  explicit ProgressBar(bool enabled) {
    if (!enabled) {
      finished_ = true;
      return;
    }
    thread_ = std::thread([this] { run(); });
  }
  ~ProgressBar() { finish(); }

  // Indeterminate: spinner + phase label.
  void setIndeterminate(const std::string& phase) {
    {
      std::lock_guard<std::mutex> lk(mu_);
      mode_ = kSpin;
      phase_ = phase;
      done_ = 0;
      total_ = 0;
    }
    render();
  }

  // Determinate: bar reads `done` (atomic) up to `total`.
  void setDeterminate(const std::string& phase, size_t total) {
    {
      std::lock_guard<std::mutex> lk(mu_);
      mode_ = kBar;
      phase_ = phase;
      done_ = 0;
      total_ = total;
    }
    render();
  }

  void finish() {
    {
      std::lock_guard<std::mutex> lk(mu_);
      if (finished_) return;
      finished_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    // Clear the progress line.
    std::fputs("\r", stderr);
    for (int i = 0; i < width_; ++i) std::fputc(' ', stderr);
    std::fputs("\r", stderr);
    std::fflush(stderr);
  }

  nix_tree::Progress asProgress() {
    nix_tree::Progress p;
    p.indeterminate = [this](const std::string& phase) {
      setIndeterminate(phase);
    };
    p.determinate = [this](const std::string& phase, size_t total) {
      setDeterminate(phase, total);
    };
    p.advance = [this](size_t done) {
      done_.store(done, std::memory_order_relaxed);
    };
    return p;
  }

 private:
  void run() {
    auto next = std::chrono::steady_clock::now();
    while (true) {
      next += std::chrono::milliseconds(100);
      {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_until(lk, next, [this] { return finished_; });
        if (finished_) return;
      }
      render();
    }
  }

  void render() {
    std::lock_guard<std::mutex> lk(mu_);
    std::string line;
    {
      if (mode_ == kSpin) {
        static const char* frames[] = {"|", "/", "-", "\\"};
        line = std::string(frames[spin_ % 4]) + " " + phase_;
        ++spin_;
      } else {
        size_t d = done_.load(std::memory_order_relaxed);
        size_t t = total_;
        int pct = t ? (int)(d * 100 / t) : 100;
        int barW = 20;
        int filled = t ? (int)(d * barW / t) : barW;
        if (filled > barW) filled = barW;
        std::string bar(filled, '#');
        bar += std::string(barW - filled, '-');
        line = phase_ + " [" + bar + "] " + std::to_string(d) + "/" +
               std::to_string(t) + " (" + std::to_string(pct) + "%)";
      }
    }
    // Truncate to a reasonable width and pad to overwrite the previous line.
    if ((int)line.size() > 70) line = line.substr(0, 70);
    width_ = std::max(width_, (int)line.size());
    std::fputs("\r", stderr);
    std::fputs(line.c_str(), stderr);
    // Pad the remainder so a shorter line clears the previous.
    for (int i = (int)line.size(); i < width_; ++i) std::fputc(' ', stderr);
    std::fflush(stderr);
  }

  enum Mode { kSpin, kBar };
  std::mutex mu_;
  std::condition_variable cv_;
  Mode mode_ = kSpin;
  std::string phase_{"starting"};
  std::atomic<size_t> done_{0};
  size_t total_ = 0;
  unsigned spin_ = 0;
  int width_ = 0;
  bool finished_ = false;
  std::thread thread_;
};

}  // namespace

int main(int argc, char** argv) {
  Opts opts;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 < argc) return argv[++i];
      std::cerr << "Error: missing value for " << a << "\n";
      std::exit(1);
    };
    if (a == "-h" || a == "--help") {
      printHelp();
      return 0;
    } else if (a == "--version") {
      opts.version = true;
    } else if (a == "--store") {
      opts.store = next();
    } else if (a == "--file") {
      opts.file = next();
    } else if (a == "--derivation") {
      opts.derivation = true;
    } else if (a == "--impure") {
      opts.impure = true;
    } else if (a == "--dot") {
      opts.dot = true;
    } else if (a == "--web") {
      opts.web = true;
    } else if (a == "--html") {
      opts.html = true;
    } else if (a == "--port" || a.starts_with("--port=")) {
      auto value = a == "--port" ? next() : a.substr(7);
      uint16_t port;
      auto end = value.data() + value.size();
      auto result = std::from_chars(value.data(), end, port);
      if (result.ec != std::errc{} || result.ptr != end) {
        std::cerr << "Error: --port must be an integer from 0 to 65535\n";
        return 1;
      }
      opts.port = port;
    } else if (a == "--timing") {
      opts.timing = true;
    } else if (a.rfind("--", 0) == 0) {
      std::cerr << "Error: unknown option " << a << "\n";
      return 1;
    } else {
      opts.installables.push_back({a});
    }
  }

  if (opts.version) {
    std::cout << "nix-tree " << NIX_TREE_VERSION << "\n";
    return 0;
  }

  if (opts.web + opts.html + opts.dot > 1) {
    std::cerr << "Error: choose only one of --web, --html or --dot\n";
    return 1;
  }
  if (opts.port && !opts.web) {
    std::cerr << "Error: --port requires --web\n";
    return 1;
  }

  if (opts.installables.empty()) {
    auto roots = defaultRoots();
    if (roots.empty()) {
      std::cerr << "Error: No store path given.\n";
      return 1;
    }
    opts.installables = std::move(roots);
  }

  nix_tree::StoreEnvOptions seo;
  seo.isDerivation = opts.derivation;
  seo.isImpure = opts.impure;
  seo.storeURL = opts.store;
  seo.file = opts.file;

  bool wantTiming = opts.timing;
  if (const char* env = std::getenv("NIX_TREE_TIMING"))
    if (env[0] != '\0' && env[0] != '0') wantTiming = true;

  nix_tree::Timing timing(wantTiming);
  auto tStart = std::chrono::steady_clock::now();
  auto end = tStart;

  const bool interactive = !opts.dot && !opts.html && isatty(STDERR_FILENO);
  ProgressBar progressBar(interactive);
  nix_tree::Progress progress = progressBar.asProgress();

  auto* report = interactive ? &progress : nullptr;
  try {
    nix_tree::StoreEnv<nix_tree::PathStats> stats;
    nix_tree::withStoreEnv(
        seo, opts.installables,
        [&](const nix_tree::StoreEnv<nix_tree::Unit>& env) {
          if (opts.dot) {
            nix_tree::Timing::Section section(&timing, "dot output");
            std::cout << nix_tree::storeEnvToDot(env);
          } else {
            stats = nix_tree::calculatePathStats(env, &timing, report);
          }
        },
        &timing, report);
    progressBar.finish();

    std::string page;
    if (opts.web || opts.html) {
      nix_tree::Timing::Section section(&timing, "web snapshot");
      page = nix_tree::webPage(stats, opts.html);
      stats = {};  // Only the serialized snapshot is needed while serving.
      if (opts.html) std::cout << page;
    }
    end = std::chrono::steady_clock::now();
    if (opts.web)
      nix_tree::serveWeb(page, opts.port.value_or(0));
    else if (!opts.dot && !opts.html)
      nix_tree::run(stats);
  } catch (const std::exception& e) {
    progressBar.finish();
    std::cerr << "Error: " << e.what() << "\n";
    return 1;
  }

  if (wantTiming) {
    long long totalMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(end - tStart)
            .count();
    std::fprintf(stderr, "nix-tree timing:\n");
    for (const auto& e : timing.entries)
      std::fprintf(stderr, "  %-24s: %5lld ms\n", e.label.c_str(), e.ms);
    std::fprintf(stderr, "  %-24s: %5lld ms\n",
                 (opts.dot || opts.html) ? "total" : "startup", totalMs);
  }
  return 0;
}

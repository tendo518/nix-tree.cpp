#pragma once

#include <chrono>
#include <mutex>
#include <string>
#include <vector>

namespace nix_tree {

// Lightweight timing collector. When `enabled` is false (the default) every
// operation is a no-op, so the library pays nothing when timing is off.
//
// Usage: create a `Timing`, pass `&timing` into `withStoreEnv` /
// `calculatePathStats`. Use `Timing::Section section(&timing, "label")` (RAII)
// to record an elapsed span, or `timing.lap("label", ms)` to record manually.
struct Timing {
  bool enabled = false;
  struct Entry {
    std::string label;
    long long ms = 0;
  };
  std::vector<Entry> entries;
  std::mutex mutex;

  explicit Timing(bool on = false) : enabled(on) {}

  void record(const std::string& label, long long ms) {
    if (!enabled) return;
    std::lock_guard lock(mutex);
    entries.push_back({label, ms});
  }

  // RAII section: records elapsed ms from construction to destruction.
  struct Section {
    Timing* owner;
    std::string label;
    std::chrono::steady_clock::time_point start;
    Section(Timing* t, std::string label)
        : owner(t),
          label(std::move(label)),
          start(std::chrono::steady_clock::now()) {}
    ~Section() {
      if (owner && owner->enabled) {
        auto end = std::chrono::steady_clock::now();
        long long ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(end - start)
                .count();
        owner->record(label, ms);
      }
    }
    Section(const Section&) = delete;
    Section& operator=(const Section&) = delete;
  };
};

}  // namespace nix_tree

#pragma once

#include <atomic>
#include <functional>
#include <string>

namespace nix_tree {

// Optional progress reporting hook. The library calls these from within
// `withStoreEnv` / `calculatePathStats` to report startup progress. When null
// (the default), there is zero overhead.
//
//  - indeterminate(phase): a phase of unknown length is running (e.g. a nix
//    CLI call). The renderer is expected to animate a spinner.
//  - determinate(phase, total) starts a bar, advance(done) updates it.
struct Progress {
  std::function<void(const std::string&)> indeterminate;
  std::function<void(const std::string&, size_t)> determinate;
  std::function<void(size_t)> advance;
};

}  // namespace nix_tree

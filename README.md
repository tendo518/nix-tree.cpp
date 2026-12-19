# nix-tree.cpp

Browse Nix dependencies in a terminal or a web browser. Find large closures,
trace why a package is present, or export an interactive snapshot.

This standalone C++20 port of [nix-tree](https://github.com/utdemir/nix-tree)
keeps the executable name `nix-tree`. It uses the Nix CLI (`nix` and
`nix-instantiate`) to read the store.

## Quick start

From the project directory with Nix flakes enabled, run either interface.

```bash
nix run . -- /run/current-system
nix run . -- --web /run/current-system
```

To build locally, run `nix build` or `nix-build .` with a configured
`<nixpkgs>`. Both produce `./result/bin/nix-tree`. You can use this path
alongside an existing installation of the Haskell version.

Without an installable, nix-tree looks for the user profile, Home Manager
profile and current system. You can also pass several installables, store
paths or flake references. Use `--derivation` to see build dependencies.

## Browser

```bash
# Print a local URL and serve until Ctrl+C
./result/bin/nix-tree --web /run/current-system

# Choose a fixed port
./result/bin/nix-tree --web --port 8080 ~/.nix-profile

# Write an interactive file that opens offline without a running server
./result/bin/nix-tree --html /run/current-system > dependencies.html
```

Open the printed URL in your browser. The read-only server binds to
`127.0.0.1` and picks a free port unless you specify one. It serves the
snapshot taken at startup. Restart it to pick up changes to a profile.
The offline HTML file contains all store paths, relationships, sizes and
signature key names in the snapshot. Review it before sharing.

- Expand a branch with the arrow beside its name. Shared dependencies can
  appear in multiple branches. **All paths** lists each store path once.
- Select a row to see its full path, signature keys, direct dependencies
  and the paths that use it. On small screens, tap a row to open details.
- Select a heading to sort or reverse the order. On narrow screens, use
  the sort menu to choose which size to display.
- Press `/` to search by name, hash or store path. Press Enter to reveal
  a shortest route in the tree. Escape restores the previous selection.
- **Dependency routes** includes the current and shortest routes. The
  browser lists up to 50 routes and limits extra work on large graphs.
- Press `?` for shortcuts and size definitions. Navigation, search and
  sorting run in the browser without further Nix commands.

## Terminal

At a single root the list below it previews its direct dependencies.
Press Enter to browse them. The layout switches between one, two and three
columns based on the available width and the previous level. Narrow tables
prioritize the active size metric. The minimum terminal size is 36 × 10.

| Keys | Action |
| --- | --- |
| `j` / `k`, ↓ / ↑ | Select the next or previous path |
| `h` / `l`, ← / → | Go back or enter the selected path |
| `Enter` | Open dependencies or follow a search result or route |
| `PgUp` / `PgDn` | Move by one visible page |
| `Home` / `End` | Jump to the first or last item |
| `v` | Toggle between a full-width list and automatic layout |
| `s` | Sort by closure size, added size, NAR size or name |
| `i` | Inspect the full store path, signatures and scrollable parent list |
| `/` | Search by name or hash. Use ↑↓ to select and ←→ to edit |
| `w` | Show route summaries. Use `v` for full routes, ←→ to scroll and Home/End to see either end |
| `y` | Copy the store path using xsel, xclip, wl-copy or pbcopy |
| `?` | Show help and the size glossary |
| `Esc` | Close a dialog or quit. Outside search, `q` also works |

The search index is built on first use. The route dialog lists up to 10,000
routes and stops after one million node visits. Set `NO_COLOR=1` for a
monochrome terminal.

## Sizes and other output

- **Closure** counts the path and all its transitive dependencies once.
- **Added** measures how much of the combined root closure disappears if
  you remove this path. Other routes can keep shared dependencies alive.
- **NAR** measures the path itself.

```bash
./result/bin/nix-tree --dot /run/current-system > graph.dot
./result/bin/nix-tree --timing ~/.nix-profile
./result/bin/nix-tree --help
```

`--timing` or `NIX_TREE_TIMING=1` prints a breakdown to stderr after exit.
Startup timing excludes time spent browsing. DOT export skips statistics
and search indexing. Choose only one of `--web`, `--html` and `--dot`.

## Development

The build uses CMake 3.18 or newer, a C++20 compiler, ncurses, libmicrohttpd and
nlohmann_json. Browser assets in `web/` are compiled into the executable.
No JavaScript build tool or external web service is required.

```bash
nix develop  # or nix-shell
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j4
ctest --test-dir build-release --output-on-failure
./build-release/nix-tree --web /run/current-system
```

CMake uses installed nlohmann_json and Catch2 packages when available and
falls back to FetchContent. To omit tests and Catch2, configure with
`-DBUILD_TESTING=OFF`. Python 3 enables the CLI, pseudo-terminal and loopback
integration tests. The server test skips builders that forbid loopback sockets.
Run `nix flake check` to build and test the packaged executable.

## License

[BSD 3-Clause](LICENSE). The original Haskell implementation is by Utku Demir
and contributors.

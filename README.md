# nix-tree.cpp

[简体中文](README.zh-CN.md) · [Quick start](#quick-start) · [Terminal](#terminal) · [Web](#web) · [Development](#development)

Explore Nix dependencies in a terminal or browser. Search for a package,
trace which paths pulled it in, and see how much of its closure is shared.
Save the same interactive graph as a single HTML file to open offline.

This C++20 port of [nix-tree](https://github.com/utdemir/nix-tree) keeps
the command name `nix-tree`.

![Terminal showing two routes from nix to nix-flake, directly and through nix-cmd](docs/images/terminal.png)

## Quick start

With Nix flakes enabled, try it without installing anything into your profile.

```sh
# Browse the available user profiles and current system
nix run github:tendo518/nix-tree.cpp

# Serve the current NixOS closure on localhost
nix run github:tendo518/nix-tree.cpp -- --web /run/current-system
```

For a small example, build the tool and browse its own dependencies.
The remaining examples use this local executable.

```sh
nix build github:tendo518/nix-tree.cpp
./result/bin/nix-tree ./result
```

Press `/`, type `ncurses`, then press `Enter` to jump to the first match.
Press `w` to see which packages pull it in. Select a route and press `Enter` to
follow it, or `Esc` to return. Press `q` to quit.

## Reading the sizes

In the screenshot, `nix-flake` has a **168.66 MiB** closure but adds just
**869 KiB**. Other branches already reach all of its dependencies.

| Column | What it counts |
| --- | --- |
| **Closure** | The selected path and everything it depends on, counting each store path once. |
| **Added** | The bytes that would become unreachable from all selected roots if this path were removed from the graph. |
| **NAR** | The size of the selected path alone in Nix archive format. |

Sort by **Added** to find dependencies that contribute the most unique data.
The values depend on the roots you chose. Other profiles and generations may
still reference those paths, so garbage collection can reclaim a different amount.

## Terminal

| Keys | Action |
| --- | --- |
| `j` / `k`, ↓ / ↑ | Move down or up |
| `h` / `l`, ← / → | Go back or browse dependencies |
| `Enter` | Open the selection or follow a search result or route |
| `PgUp` / `PgDn`, `Home` / `End` | Move a page or jump to either end |
| `/` | Search by name or hash. Use ↑ / ↓ to select and ← / → to edit |
| `w` | Show dependency routes. Press `v` for full routes and ← / → to scroll |
| `s` | Cycle through closure size, added size, NAR size and name |
| `v` | Switch between a full-width list and the automatic layout |
| `i` | Inspect the store path, signature keys and direct parents |
| `y` | Copy the full store path |
| `?` | Show shortcuts and size definitions |
| `Esc` | Close a dialog or quit. Outside search, `q` also works |

The layout adapts to the terminal down to 36 columns by 10 rows. Set
`NO_COLOR=1` for monochrome output. Copying uses `xsel`, `xclip`, `wl-copy`
or `pbcopy`, whichever succeeds first.

## Web

```sh
./result/bin/nix-tree --web ./result
./result/bin/nix-tree --web --port 8080 ./result
./result/bin/nix-tree --html ./result > dependencies.html
```

Open the printed URL. The read-only server listens on `127.0.0.1` and picks
a free port by default. Stop it with Ctrl+C. Restart it to refresh the snapshot.

![Web tree with nix-flake selected, its sizes and direct dependencies in the details panel](docs/images/web.png)

- **Tree** shows a path under each parent that references it. **All paths**
  lists each store path once. Click a column heading to sort or reverse it.
- Press `/` to search by name, hash or full path. Press `Enter` to reveal a
  shortest route. **Used by** shows direct parents.
- Press `w` for **Dependency routes**. Both interfaces retain the current
  and a shortest route. To keep large graphs responsive, the browser lists
  up to 50 routes and the terminal up to 10,000. Traversal limits can reduce these counts.

The HTML export embeds the graph, scripts and styles. Anyone with a browser
can explore it offline. Review the store paths, relationships, sizes and
signature key names before sharing the file.

## More examples

```sh
# Explore two roots together on NixOS
./result/bin/nix-tree ./result /run/current-system

# Inspect build dependencies from a directory containing flake.nix
./result/bin/nix-tree --derivation .

# Export Graphviz DOT and write timings to stderr
./result/bin/nix-tree --dot --timing ./result > graph.dot
```

Pass store paths, profiles or flake references. If a flake output is missing
from the store, build it first or use `--derivation` to inspect the build graph.
Use `--store` to select a store, `--file` to resolve attributes from a Nix file,
and `--impure` to allow impure evaluation. Run `./result/bin/nix-tree --help`
for the full CLI.

Choose one output mode per invocation (`--web`, `--html` or `--dot`).
`--timing` or `NIX_TREE_TIMING=1` reports timings on exit. Startup time
excludes time spent browsing.

## Development

```sh
git clone https://github.com/tendo518/nix-tree.cpp.git
cd nix-tree.cpp
nix build
nix flake check

# For incremental builds
nix develop
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
./build/nix-tree ./result
```

With a configured `<nixpkgs>`, `nix-build .` and `nix-shell` also work.
At runtime, keep `nix` and `nix-instantiate` on `PATH`.

For a direct CMake build, use CMake 3.18+, a C++20 compiler, ncurses,
libmicrohttpd and nlohmann_json. CMake embeds [the web UI](web/) into the
binary. No Node.js toolchain is needed. CMake fetches nlohmann_json and
Catch2 3 if missing. Python 3 enables the CLI, terminal and loopback tests.
The server test skips environments that forbid loopback sockets.
Use `-DBUILD_TESTING=OFF` to skip tests and the Catch2 dependency.

## License

[BSD 3-Clause](LICENSE). Based on the original Haskell implementation
by Utku Demir and contributors.

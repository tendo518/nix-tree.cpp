# nix-tree.cpp

[English](README.md) · [快速开始](#快速开始) · [终端操作](#终端操作) · [网页版](#网页版) · [性能对比](#性能对比) · [本地开发](#本地开发)

在终端或浏览器里查看 Nix 依赖图。你可以查出哪个包引入了某个依赖，
看看它和其他包共享了多少内容，也可以把整张图导出为一个能离线交互的 HTML 文件。

这是 [nix-tree](https://github.com/utdemir/nix-tree) 的 C++20 移植版，
沿用 `nix-tree` 命令名。

![终端中从 nix 到 nix-flake 的两条依赖链，其中一条经过 nix-cmd](docs/images/terminal.png)

## 快速开始

启用 Nix Flakes 后，可以直接运行，无需安装到个人 profile。

```sh
# 在终端查看当前可用的用户环境和系统环境
nix run github:tendo518/nix-tree.cpp

# 在浏览器中查看当前 NixOS 系统的依赖
nix run github:tendo518/nix-tree.cpp -- --web /run/current-system
```

想先试一个小例子，可以构建这个工具，查看它自身的依赖。
下文的示例都使用这一步生成的可执行文件。

```sh
nix build github:tendo518/nix-tree.cpp
./result/bin/nix-tree ./result
```

按 `/`，输入 `ncurses`，按 `Enter` 跳到第一个匹配项。
再按 `w` 查看哪些依赖链引入了它。选中一条后按 `Enter` 沿这条路径定位，
按 `Esc` 返回，按 `q` 退出。

## 怎样看懂三种大小

上图中的 `nix-flake` 依赖闭包有 **168.66 MiB**，但它额外引入的内容只有
**869 KiB**。原因是其他分支也能到达它的所有依赖。

| 列名 | 计算范围 |
| --- | --- |
| **Closure** | 当前路径及其直接、间接依赖的大小总和。同一个存储路径只算一次。 |
| **Added** | 假设从图中移除当前路径，所有选定的根都无法再访问到的那部分内容的大小。 |
| **NAR** | 仅当前路径自身的 Nix 归档大小。 |

想找出哪些包独自引入的内容最多，可以按 **Added** 排序。这个数值取决于你传入的根路径。
其他 profile 或历史版本仍可能引用这些路径，因此垃圾回收实际能释放的空间可能不同。

## 终端操作

| 按键 | 功能 |
| --- | --- |
| `j` / `k`、↓ / ↑ | 下移或上移 |
| `h` / `l`、← / → | 返回上一级或进入依赖列表 |
| `Enter` | 打开选中项，或跳到搜索结果、依赖链对应的位置 |
| `PgUp` / `PgDn`、`Home` / `End` | 翻页或跳到首尾 |
| `/` | 按包名或哈希搜索。用 ↑ / ↓ 选择结果，← / → 移动输入光标 |
| `w` | 查看依赖链。按 `v` 显示完整路径，用 ← / → 横向滚动 |
| `s` | 在闭包大小、额外大小、NAR 大小和名称之间切换排序 |
| `v` | 切换全宽列表和自动布局 |
| `i` | 查看完整存储路径、签名密钥名称，以及直接引用它的包 |
| `y` | 复制完整存储路径 |
| `?` | 查看快捷键和大小说明 |
| `Esc` | 关闭弹窗或退出。搜索框外也可以按 `q` |

界面会随终端宽度调整，最小支持 36 列 × 10 行。设置 `NO_COLOR=1` 可启用单色显示。
复制路径时会依次尝试 `xsel`、`xclip`、`wl-copy` 和 `pbcopy`，直到成功。

## 网页版

```sh
./result/bin/nix-tree --web ./result
./result/bin/nix-tree --web --port 8080 ./result
./result/bin/nix-tree --html ./result > dependencies.html
```

运行 `--web` 后，在浏览器打开终端打印的地址。只读服务仅监听 `127.0.0.1`，
默认自动选择空闲端口。按 Ctrl+C 停止服务。依赖发生变化后，重新启动服务即可更新快照。

![网页版选中 nix-flake，右侧显示大小和直接依赖](docs/images/web.png)

- **Tree** 按引用关系展开，同一依赖可以出现在多个分支中。**All paths** 将每个存储路径只列一次。点击列标题可排序，再点一次反转顺序。
- 按 `/` 搜索包名、哈希或完整路径。按 `Enter` 跳到一条最短依赖链。**Used by** 会列出直接引用当前路径的包。
- 按 `w` 查看 **Dependency routes**。两个界面都会保留当前依赖链和一条最短依赖链。为了让大图也能及时响应，网页版最多列出 50 条，终端最多列出 10,000 条。达到遍历上限时可能提前停止。

`--html` 会把数据、脚本和样式写入同一个文件。接收者只需浏览器就能离线查看。
分享前请检查文件中包含的存储路径、依赖关系、大小和签名密钥名称。

## 更多用法

```sh
# 在 NixOS 上同时查看两个根路径
./result/bin/nix-tree ./result /run/current-system

# 在含有 flake.nix 的目录下查看构建依赖
./result/bin/nix-tree --derivation .

# 导出 Graphviz DOT，耗时信息单独写入标准错误
./result/bin/nix-tree --dot --timing ./result > graph.dot
```

可以传入存储路径、profile 或 flake 引用。如果本地还没有某个 flake 的构建产物，
可以先构建它，或用 `--derivation` 查看构建依赖。`--store` 指定存储后端，
`--file` 从 Nix 文件解析属性，`--impure` 允许求值时读取外部状态。
运行 `./result/bin/nix-tree --help` 查看完整参数。

每次运行只能选用 `--web`、`--html`、`--dot` 中的一种输出模式。
使用 `--timing` 或设置 `NIX_TREE_TIMING=1`，程序会在退出时打印耗时。
启动耗时不包含浏览时间。

## 性能对比

在测试机上直接运行 `nix-tree`，会同时读取用户 profile 和当前系统。
优化启动查询后，首屏耗时从 Haskell 版的 **3.33 秒** 缩短到 C++ 版的 **0.51 秒**，等待时间减少 **84.7%**。

表中每组数据按 **Haskell → C++** 排列。首屏加速比用两版未取整的首屏耗时中位数计算。

| 测试场景 | 路径数 | 首屏 (ms) | 首屏加速比 | 峰值内存 (MiB) |
| --- | ---: | ---: | ---: | ---: |
| 无参数启动 | 3,509 | 3,328 → 511 | **6.52×** | 89.2 → 27.4 |
| 当前系统 | 2,701 | 2,056 → 393 | **5.23×** | 80.5 → 22.6 |
| nix-tree.cpp `.drv` | 901 | 481 → 154 | **3.12×** | 65.1 → 14.5 |
| Chromium | 341 | 199 → 79 | **2.52×** | 57.2 → 12.0 |
| kitty | 147 | 157 → 53 | **2.95×** | 39.2 → 10.1 |
| Nix | 61 | 133 → 40 | **3.34×** | 31.8 → 10.0 |
| nix-tree.cpp | 19 | 124 → 34 | **3.60×** | 29.6 → 9.9 |

<details>
<summary>测试环境和指标说明</summary>

两版均为 0.7.0，统一使用 nixpkgs `23bf3288` 构建。
[Haskell 版](https://github.com/utdemir/nix-tree/commit/4baa2a0f808bbb229a1ef4a35882d763a2b6add4)
使用 GHC 9.12.4.20261102，保留项目默认的 `-N` 参数。
[C++ 版](https://github.com/tendo518/nix-tree.cpp/commit/d899fec11acb4f37944852bad400789d97795bb6)
使用 GCC 16.2.0，以 Release 模式构建。

测试机运行 NixOS 和 Nix 2.35.6，配备 8 核 ARM64 处理器和 15 GiB 内存。
每组预热 2 轮，再交替运行两版各 16 次，取中位数。表格数据来自启动查询优化后的版本。每次启动新进程，保留系统和 Nix 缓存。
实际耗时会随硬件和依赖图结构变化。

- **首屏**从启动进程计时，到 120 × 32 伪终端收到依赖视图的最后一行为止，包含 Nix 查询和路径统计。
  测试直接启动可执行文件，跳过 `nix run`。
- **峰值内存**取首屏出现时主进程的峰值常驻内存，不含 Nix 子进程和守护进程。
- **搜索跳转**从首屏出现后立即按下 `/` 开始，自动输入 8 位哈希前缀并按 `Enter`，直到选中同一个 zlib 路径。
  追加 8 轮测试中，无参数启动为 495.0 → 23.7 ms，当前系统为 377.9 → 18.5 ms。
  Haskell 在后台建索引，C++ 在首次搜索时建索引，因此单看首次弹出搜索框，Haskell 仍然更快。
- 本次优化对已经是 store 路径的输入合并了根路径和递归 `path-info` 查询，并跳过不需要求值时的 `nix-instantiate` 和 Nix 版本检测。
  flake、`--file` 和 `--derivation` 输入仍沿用原来的解析路径。

7 组依赖图共 7,679 条路径记录，两版计算的 NAR、Closure 和 Added 字节数逐条一致。

</details>

## 本地开发

```sh
git clone https://github.com/tendo518/nix-tree.cpp.git
cd nix-tree.cpp
nix build
nix flake check

# 增量构建
nix develop
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
./build/nix-tree ./result
```

配置了 `<nixpkgs>` 也可以使用 `nix-build .` 和 `nix-shell`。
运行时需要能在 `PATH` 中找到 `nix` 和 `nix-instantiate`。

直接用 CMake 构建需要 CMake 3.18 或更高版本、C++20 编译器、ncurses、
libmicrohttpd 和 nlohmann_json。[网页资源](web/) 会编译进可执行文件，无需 Node.js。
如果缺少 nlohmann_json 或 Catch2 3，CMake 会自动下载。安装 Python 3 后可以运行
命令行、终端和本地 Web 服务测试。禁止回环连接的环境会跳过服务测试。
使用 `-DBUILD_TESTING=OFF` 可以跳过测试和 Catch2 依赖。

## 许可证

采用 [BSD 3-Clause](LICENSE) 许可证。原版 Haskell 实现由 Utku Demir 和贡献者编写。

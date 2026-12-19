# nix-tree.cpp

[English](README.md) · [快速开始](#快速开始) · [终端操作](#终端操作) · [网页版](#网页版) · [本地开发](#本地开发)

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

---
title: KuTACC 源码剖析：构建、ABI 与动态库设计
date: 2026-12-10 10:51:00
author: 矢量薄荷
categories:
  - 高性能计算
  - 鲲鹏软件栈
  - 编译与工具链
tags:
  - KuTACC
  - CMake
  - 毕昇编译器
  - ABI
  - 动态库
  - 鲲鹏
description: KuTACC 鲲鹏 Transformer 加速库的源码剖析：build.sh 构建、CMake 组织、毕昇编译器、ABI 版本与 SO 兼容性、stdc++ 构建。
cover: /covers/cover10.webp
---

> 仓库：[gitee.com/XeonYZhang/kutacc](https://gitee.com/XeonYZhang/kutacc)
> 系列导航：[鲲鹏 HPC 软件栈全景](/2026/12/10/13-鲲鹏HPC软件栈全景/)
>
> 本文聚焦 KuTACC 这一层——一个 C++ 库。库本身写得再快，如果构建/发布链有问题（ABI 不兼容、符号找不到、stdlib 冲突），上层 kpex 也挂不上。所以这一篇讲的是"库怎么造出来、怎么发布出去"。

---

## 一、KuTACC 是什么

全称 **K**unpeng **U**nifined **T**ransformer **A**ccelerated **C**ompute **C**omponent（库）。定位就一句话：**高效实现 Transformer 模型推理在鲲鹏处理器上的执行**。

它是整套栈的**最底层**：上面 kpex 链接它、AlphaFold2 通过 kpex 间接用它。它不依赖 PyTorch，对外是纯 C++ 接口 + 动态库。这种"纯库、不绑框架"的设计是有意为之——同一套算子库以后可以挂进别的框架，而不只是 PyTorch。

当前明确支持的应用是 **AlphaFold2 v1.0**（见 README 的"支持的应用"表）。

---

## 二、依赖：HPCKit、毕昇编译器、KUPL

KuTACC 不用系统默认的 GCC 构建，而是用 **HPCKit** 里的 **毕昇编译器（Bisheng）**和 **KUPL（Kunpeng Unified Performance Library）**：

- **毕昇编译器**：基于 LLVM 的鲲鹏优化编译器，对 ARM SVE 向量化、自动循环展开有针对性优化。这是 KuTACC 能拿到性能的前提——同样的算子代码，毕昇编译出来的向量化质量比通用 GCC 高。
- **KUPL**：鲲鹏统一性能库，提供底层 BLAS / 向量算子原语。KuTACC 在其上做 Transformer 级别的算子封装。

> 这意味着 KuTACC **不能随便拿个 GCC 就编**——构建环境必须先装 HPCKit。这点在排错时是第一道排查项：编译报错先确认 `which bisheng-clang` / HPCKit 的 `module` 是否加载。

---

## 三、构建：build.sh + CMake

### 构建命令

```bash
sh build.sh --install_path=/path/to/your/kutacc-path --build_type=Release/Debug
```

`build.sh` 是对 CMake 的一层封装，支持两个关键参数：

| 参数 | 作用 |
| --- | --- |
| `--install_path` | 安装到任意指定路径（不写死 prefix） |
| `build_type` | `Release` / `Debug`，对应 CMake 的 `CMAKE_BUILD_TYPE` |

仓库用 **CMake** 管理（根目录有 `CMakeLists.txt`），目录结构是典型的 CMake 工程布局：

```
kutacc/
├── CMakeLists.txt
├── build.sh
├── cmake/          # CMake 模块/工具链
├── include/        # 对外头文件
├── src/            # 库实现
├── test/           # 测试
└── thirdparty/     # 第三方（KUPL 等）
```

### 安装后的环境变量

装完之后，上层要用 KuTACC，靠两个环境变量定位：

```bash
export KUTACC_LIB=/path_to_kutacc/install/lib
export KUTACC_INCLUDE=/path_to_kutacc/install/include
```

上层编译时挂上头文件和库路径：

```bash
export CXXFLAGS="-I${KUTACC_INCLUDE}"
export LDFLAGS="-L${KUTACC_LIB}"
export LDLIBS="-lkutacc"

g++/clang xxx.o $(LDFLAGS) $(LDLIBS) -o $@
g++/clang $(CXXFLAGS) -c xxx.cpp -o xxx.o
```

如果项目本身用 CMake，推荐用 target 接口（比全局变量干净）：

```cmake
target_include_directories(yourapp PRIVATE ${KUTACC_INCLUDE})
target_link_libraries(yourapp PRIVATE ${KUTACC_LIB})
```

---

## 四、关键工程问题：ABI 版本与 SO 兼容性

这是这一层最值得讲的工程问题，也是本人提交记录里反复出现的主题。

### 问题：动态库升级后，上层链接断了

KuTACC 是动态库（`.so`）。一旦库的符号布局变了（加了/删了导出符号、改了函数签名），上层重新链接时要么找不到符号、要么行为漂移。提交记录里有两个直接相关的修复：

- `include/`：**add ABI version to ensure SO compatibility** —— 给库加 ABI 版本号，保证 SO 向后兼容；
- `thirdparty/`：**修复 kupl 符号找不到问题** —— 第三方 KUPL 的符号链接问题。

### 为什么 ABI 版本号重要

动态库的 ABI（Application Binary Interface）版本号控制的是"二进制兼容性"。加了 ABI 版本号之后：

- 库小版本升级（修 bug、加非破坏性算子）→ 主版本号不变 → 上层（kpex）**不用重编**，直接换 `.so` 即可；
- 库做了破坏性改动 → 主版本号 bump → 上层必须重编。

这对一套"算子库 ↔ 框架扩展 ↔ 应用"的栈尤其关键：KuTACC 一改，如果没 ABI 版本号兜底，kpex 那层就要跟着重编重测，链式爆炸。**给底层库加 ABI 版本号，是把"升级的爆炸半径"控制在库本身**。

> 排错经验：kpex 报 `undefined symbol: kutacc_xxx` 时，第一反应不是改代码，而是先核对 KuTACC 的 ABI 版本和 kpex 编译时链接的是不是同一个版本——`ldd` / `nm -D` 比读源码快。

---

## 五、关键工程问题：用 stdc++ 还是 libc++ 构建

提交记录里有一条很显眼：`!33 基于stdc++库编译kutacc`，而且是在 `stdcpp-version` 分支上**强推（force push）**多次——说明这是个反复试错的过程。

### 背景冲突

KuTACC 默认用 HPCKit 的毕昇编译器构建，毕昇默认链 **libc++**（LLVM 的 C++ 标准库）。但 kpex（上层）是用 `pip install` 装 Python 扩展，PyTorch 的 C++ 扩展链的往往是 **libstdc++**（GCC 的）。两个 C++ 标准库混链，会出现：

- `std::string` / `std::vector` 跨库传递时 ABI 不一致 → 段错误或数据错乱；
- 异常对象跨库抛出时类型信息对不上 → catch 不到。

### 解法

提供一条**基于 libstdc++（stdc++）构建 KuTACC** 的路径，让 KuTACC 和 kpex / PyTorch 走同一个 C++ 标准库，从根上消除 ABI 不一致。这就是 `!33` 做的事——不是性能改动，是**兼容性改动**。

> 这也解释了为什么 kpex 安装时强制 `CFLAGS="-stdlib=libc++ -lc++abi"`（见 [kpex 那篇](/2026/12/10/15-kpex-PyTorch算子替换实践/)）——另一条解法是反过来让 kpex 对齐 libc++。两条路都走通的关键，是**让栈里所有 C++ 部件用同一个 stdlib**。

---

## 六、小结

KuTACC 这一层的工程价值，**不在算子实现，在构建与发布**：

1. 用毕昇 + KUPL 拿到 ARM 向量化的性能底座；
2. 用 CMake + build.sh 把库装到任意路径，靠 `KUTACC_LIB/INCLUDE` 解耦；
3. 用 **ABI 版本号**把升级的爆炸半径控制在库自身；
4. 提供 **stdc++ 构建路径**，消除和上层 PyTorch 生态的 C++ 标准库冲突。

底层库把"二进制兼容性"管好了，中间层 kpex 才敢放心地链接它、替换算子。下一篇讲 kpex 怎么做这个"链接 + 替换"。

> 下一篇：[kpex：在鲲鹏上扩展 PyTorch 的算子替换实践](/2026/12/10/15-kpex-PyTorch算子替换实践/)
> 回到：[鲲鹏 HPC 软件栈全景](/2026/12/10/13-鲲鹏HPC软件栈全景/)

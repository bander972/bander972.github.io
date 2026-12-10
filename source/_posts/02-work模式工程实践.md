---
title: work 模式工程实践
date: 2026-12-07 10:19:59
author: 矢量薄荷
categories:
  - 工程方法论
  - AI 协作
tags:
  - AI协作
  - work模式
description: work 模式工程实践
---

> 来源：5 个 work 形态会话——零拷贝/内核旁路 demo、GCC 12 编译修复、骨架代码迁移、网页扫雷、MPI/UCX/UMDK 下载与构建脚本。
> 定位：看 AI 在**有工作区、能读写文件、能跑命令**时，一件事是怎么从需求变成可运行物的；以及哪些环节最容易"看起来完成、实际没完成"。

---

## 一、从"讲原理"到"交代码"：零拷贝 + 内核旁路 demo

需求只有一句："实现一个内核 bypass 代码和零拷贝代码的 demo"。产出是 5 个文件 + 一张对照表：

| 文件 | 作用 | 平台 |
| --- | --- | --- |
| `zero_copy_demo.c` | mmap / sendfile / splice 对比 | Linux |
| `kernel_bypass_demo.c` | io_uring / AF_XDP / 批处理 | Linux |
| `fast_file_server.c` | 零拷贝 + 内存池的文件服务器 | Linux |
| `demo_concepts.py` | 概念演示（能直接跑） | 跨平台 |
| `Makefile` | 一键编译 | Linux |

### 1.1 交付时最有价值的是这张表

| 技术 | CPU 拷贝次数 | 上下文切换 | 关键点 |
| --- | --- | --- | --- |
| 传统 read/write | 4 | 4 | 基线 |
| mmap + write | 3 | 4 | 省用户态↔内核一次拷贝 |
| sendfile | 2 | 2 | 数据不进用户态 |
| splice | **0**（页引用移动） | 2 | 必须在 pipe/socket 之间 |

**这张表比代码更可复用**：评审"零拷贝方案"时，直接问"消掉了哪几次拷贝、哪几次切换"。

### 1.2 工程细节（容易漏但决定能不能跑）

- `demo_concepts.py` 先跑通，作为**跨平台可验证的最小证据**；C 版本声明"需 Linux"。
- 编译后先 `ls -l` 确认产物，再让用户找文件——避免"代码写了但路径没交代"。
- 统一工作目录（本地工作区），交付时给绝对路径。

### 1.3 教训

AI 第一版 `kernel_bypass_demo.c` 连续两次 `Edit` 失败（`old_string not found`），最后整文件重写才成功。
**推论**：对"结构未稳定"的文件，**重写比逐点编辑可靠**；改之前先 `Read` 确认当前内容，不要凭记忆改。

---

## 二、小项目也有范式：网页扫雷

需求一句话，产出 `index.html + server.js + package.json`，能 `npm run dev` 起本地服务。

实现要点（可直接迁移到任何网格类小游戏）：

| 模块 | 做法 |
| --- | --- |
| 棋盘 | **一维数组** `board[81]`，`idx = r*COLS + c`；`-1` 表示雷，非负表示周围雷数 |
| 布雷 | 首次点击后才布雷，且排除首点格 → 保证开局不死 |
| 数字 | 遍历非雷格，统计 3×3 邻居雷数（注意边界） |
| 展开 | 点到 0 时 flood fill 连锁翻开，遇非零停止 |
| 状态 | 三个数组：`board` / `revealed` / `flagged`，渲染全由它们派生 |
| 计时 | 首点 `setInterval`，结束 `clearInterval` |

**可迁移的判断**：小游戏的正确性几乎全在"**状态数组 + 派生渲染**"这一条上。把状态和 UI 分开，逻辑就能单独测。

---

## 三、版本锁定：把"最新版"变成"确定版"

需求："下载最新 tag 版本的 mpi / ucx / umdk"。AI 没有直接 clone，而是**先列 tag 再决定**：

```bash
git ls-remote --tags <repo>        # 看全部 tag
# 选稳定版，而不是带 rc/alpha/miss 的
git clone --depth 1 --branch <tag> <repo>
git submodule update --init --recursive --depth 1
git describe --tags --exact-match  # 核对 HEAD 真的是该 tag
```

本次结果（2026-10-29）：

| 项目 | 版本 | 备注 |
| --- | --- | --- |
| Open MPI | v5.0.11 | 有 `v5.0.11rc1` 干扰，需选正式版 |
| UCX | v1.22.0 | 带 `external/gpunetio` 子模块 |
| UMDK | v26.06.0_CAM | tag 指向非 commit 对象，git 会告警但仍能 checkout，需 `git describe` 复核 |

**三个坑**：

1. **`rc/alpha/miss` 也是 tag**，按字典序取"最新"会选错；要按语义版本挑。
2. **tag 指向 annotated tag 对象而非 commit** 时，`git clone --branch` 仍可用，但日志里会出现 `is not a commit` 警告，不是失败。
3. **子模块必须显式拉**，否则源码"看起来全了"，编译时才报缺文件。

---

## 四、构建脚本：默认安全，显式破坏

给三个项目写一套 Linux 构建脚本，设计上有三条值得抄的规则：

| 规则 | 具体做法 | 为什么 |
| --- | --- | --- |
| **不污染源码树** | 独立 `build/` 与 `_install/` 前缀 | 可重复构建、可整体删除 |
| **默认不动系统** | UMDK 只出 RPM；安装要显式 `UMDK_INSTALL=1` | 构建脚本不该有"顺手装系统"的副作用 |
| **环境与构建分离** | `env.sh` 只设 `PATH`/`LD_LIBRARY_PATH`/`PKG_CONFIG_PATH` | 便于对照"是不是环境问题" |

脚本接口（`build.sh <cmd>`）：`ucx` / `ompi` / `umdk` / `all` / `deps` / `deps-umdk` / `help`。

**验证边界要写清**：本机是 Windows，只能做 `bash -n` 语法检查与 `--help` 输出检查，**没有真编译**；这类"未验证"必须显式声明，不能写"已完成"。

---

## 五、代码迁移：移动的是文件，断的是引用

需求：把 URMA-fbthrift 骨架从 UMDK 仓库根目录挪到 `fbthrift-demo/`。

正确顺序（本次实际做法）：

1. **先定位归属**：`Grep` 找出哪些文件属于骨架、哪些属于原仓库，避免误移。
2. **`git mv` 而不是 `cp + rm`**：保留历史，`git status` 显示 rename。
3. **保持内部相对结构**：`include/`、`src/`、`scripts/` 原样搬，`CMakeLists.txt` 里的 `${CMAKE_SOURCE_DIR}/include` 才不用改。
4. **同步文档里的绝对路径**：`BUILD_GUIDE.md` 里 3 处 `cd …\umdk` 改为 `cd …\umdk\fbthrift-demo`，并把目录树更新为真实布局。
5. **全仓反查**：`grep -rn "<旧路径>"` 确认没有残留引用；确认 UMDK 侧（`umdk.spec`、`README`、`src/`）不引用骨架。

**教训**：第一轮 `git mv` 把 3 个头文件和一个 `.cpp` 平铺到了新目录根部，第二轮才归位。**批量移动后必须立刻 `find` 看实际落点**，不要假设 glob 的行为。

---

## 六、GCC 12 编译修复：把"版本兼容"变成具体错误

本机原本没有任何 C++ 编译器。AI 的做法值得借鉴：**下载便携工具链实测**，而不是"静态审查通过"。

```bash
# 取 WinLibs 便携 GCC 12.3（约 900MB），解压到 .tools/mingw64
# 用与 Makefile 相同的选项复现：
g++ -std=c++20 -O3 -Wall -Wextra -mavx2 ...
```

修掉的 4 类错误：

| 错误 | 根因 | 修法 |
| --- | --- | --- |
| `posix_memalign` 不存在 | MinGW 无 glibc | 按平台分流 `_aligned_malloc` |
| `Serialized` 未声明 | 嵌套类型在命名空间作用域不可见 | 全限定 `RequestSerializer::Serialized` |
| `~Task<void>()` 报错 | 特化类内不能用 template-id 写析构 | 改注入类名 `~Task()` |
| `g_urmaCtx` 未定义 | 两个编译单元各自需要定义 | benchmark 内补一份 |

顺带修的两个**功能**问题（比编译错误更值钱）：

1. `spawn` 的模板重载对 `Task<bool>/Task<int>` 直接丢弃 → 15 个协程实际跑 0 个；改为类型擦除 `ITask + TaskHolder<T>`。
2. 限流器 `lastEmit_` 锚在 epoch + Windows 亚毫秒 `sleep_until` 直接返回 → 改为首次对齐当前时间 + "睡到 deadline 前 1ms 再自旋"，实测 100000 目标跑出 99937 QPS。

**两条通用经验**：

- **编译通过 ≠ 功能正确**。本次两个功能 bug 都是"编译零警告、运行时静默失效"，只能靠**输出断言**发现。
- **平台差异要显式分流**，而不是靠 `#ifdef` 猜；Windows 路径要真的编译一次。

---

## 七、work 形态的交付清单

一个合格的 work 会话，交付应包含：

- [ ] 可运行物（代码/脚本/文档）与**绝对路径**
- [ ] 怎么跑（命令、依赖、平台限制）
- [ ] 已验证到什么程度（编译过？跑过？只在 mock 下跑过？）
- [ ] 已知风险与未验证项
- [ ] 下一步可选项（而不是替用户做决定）

对照本分区：第 5、13 号会话做到了；第 7 号会话在"未验证"上曾含糊，后来被第 11 号会话的提交审查纠正——**这正是 [06](/2026/12/07/06-经验-AI协作工程纪律/) 要解决的问题**。

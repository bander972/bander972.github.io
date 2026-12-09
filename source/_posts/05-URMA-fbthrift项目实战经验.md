---
title: 05 - URMA-fbthrift 项目实战经验
date: 2026-12-08 11:44:31
author: 矢量薄荷
categories:
  - 高性能网络
  - RPC 与 FBThrift
tags:
  - RDMA
  - RPC
  - FBThrift
  - 实战
description: 05 - URMA-fbthrift 项目实战经验
---

> 源码仓库：[atomgit.com/XeonYZhang/umdk](https://atomgit.com/XeonYZhang/umdk)（`fbthrift-demo` 目录，含 GCC 12 修复、提交审查、shared JFR 改造、真机 checklist）

## 1. GCC 12 编译修复经验

环境：Windows 本机无 g++，下载 WinLibs MinGW 便携版 **GCC 12.3.0**（放 `.tools/mingw64/`，约 914MB，经 gh-proxy.com 镜像加速），按 `-std=c++20 -O3 -Wall -Wextra -mavx2` 复现并修复全部错误。

### 4 个编译错误及修复

| 文件 | 问题 | 修复 |
|---|---|---|
| `urma_buffer_pool.h` | `posix_memalign`/`std::aligned_alloc` 在非 glibc 平台不存在 | 平台分流：Windows 用 `_aligned_malloc`/`_aligned_free`，Linux 保留 `posix_memalign` |
| `simd_serializer.h` | `Serialized` 是 `RequestSerializer` 嵌套类型，命名空间作用域不可见 | 改全限定名 `const RequestSerializer::Serialized&` |
| `urma_coro_transport.h` | 显式特化 `Task<void>` 内构造/析构不能用 template-id 命名（`~Task<void>()`），GCC 报错 | 特化类内改回注入类名写法 `~Task()`/`Task(...)` |
| `benchmark.cpp` | `g_urmaCtx` 只在 demo.cpp 定义，benchmark 是独立编译单元未声明 | benchmark.cpp 补自己的全局定义 |

### 2 个功能性 bug（不修则演示失效）

1. **协程全部被丢弃**：`CoroScheduler::spawn` 模板重载对 `Task<bool>`/`Task<int>` 直接 `(void)task` 丢弃——"Spawned 15 coroutines" 实际跑 0 个。修复：类型擦除 `ITask` + `TaskHolder<T>`，任意 `Task<T>` 统一调度。
2. **RateLimiter 限流失效**：`lastEmit_` 默认构造为 epoch，基准点永久锚定在过去；且 Windows 亚毫秒 `sleep_until` 直接返回。修复：首次调用对齐当前时间 + "睡到 deadline 前 1ms 再自旋"。实测目标 100000 QPS 跑出 99937。

另外清理：`-Wall -Wextra` 未使用变量警告、C++20 已废弃的 `volatile` 复合赋值。

**经验**：修复后代码在 Windows（MinGW GCC 12.3）和 Linux（glibc）都能编译；`.tools/`（工具链）和 `build-out/`（构建产物）不应入库，记得配 `.gitignore`。

## 2. URMA API 使用核对要点（对照真实 urma_api.h）

逐项核对清单（均验证正确）：

- `urma_init` / `urma_get_device_list` / `urma_create_context` / `urma_delete_context` 生命周期签名。
- `urma_register_seg` 的 `urma_seg_cfg_t` 字段（va/len/token_id/flag.bs/user_ctx/iova），`URMA_ACCESS_LOCAL_ONLY|READ|WRITE`、`URMA_TOKEN_NONE` 常量与 `urma_opcode.h` 一致；UB 设备先 `urma_alloc_token_id` 再注册（与 urma_perftest 一致）。
- `urma_sge_t`（addr/len/tseg/user_tseg）：local seg 的 tseg 必须非空。
- jetty/jfc/jfr 配置结构体字段（depth、max_sge、rnr_retry、min_rnr_timer）。
- 连接流程：`urma_get_rjetty` → `urma_import_jetty` → `urma_put_rjetty`（与 perftest 一致）。
- WR/CR 字段：`wr.send.src.sge`、`flag.bs.complete_enable`、`cr.flag.bs.s_r`（s_r==1 表示接收完成）、`completion_len`。

## 3. ⭐ UB 设备 shared JFR 硬性约束（真机关键坑）

**问题**：`UrmaCoroTransport::init()` 用非共享 JFR 建 jetty（`flag.value = 0`，即 `URMA_NO_SHARE_JFR`），Mock 下能跑，但在灵衢 UB NIC 真机上 `urma_create_jetty` 直接失败。

**依据**：`urma_cp_api.c:1544` 明确 "UB dev should use share jfr!"；`urma_perftest` 也是先 `urma_create_jfr` 再走 `jetty_cfg.shared.jfr`。

**改造**（提交 `d39e6201`）：
- `init()` 检测设备类型：UB 设备先 `urma_create_jfr()` 再通过 `jettyCfg.shared.jfr` 挂到 jetty（`share_jfr = URMA_SHARE_JFR`）；非 UB 设备保留内嵌 `jfr_cfg` 路径。
- `shutdown()` 在删除 jetty 之后释放 shared JFR，生命周期顺序正确。
- **Mock 后端同步升级**：新增 `urma_create_jfr`/`urma_delete_jfr`，接收队列挂 JFR 上（shared 时多 jetty 共用同一队列）；Mock 也模拟"UB 设备拒绝非共享 JFR"行为，让 Mock 下就能提前暴露这类错误。

**经验**：Mock 后端应尽量模拟真实硬件的强制约束，而不仅是 happy path——这样 Windows 开发机上就能发现真机才会炸的问题。

## 4. 提交完整性审查方法（教训）

对提交 `275b6017 "integrate with urma api"` 的审查发现：提交自身**无法编译**（提取快照实测验证）：

1. `urma_backend.h` 没入库——提交的代码 `#include "urma_backend.h"`，但该文件是未跟踪状态，干净克隆下编译第一行就 fatal error。
2. 提交的 `demo.cpp` 还是旧 API——修复版在工作区（`M` 状态）没提交。
3. `CMakeLists.txt` 新增的 `benchmark_folly` 目标引用的 `benchmark_folly.cpp` 也未跟踪。

**审查方法论**：
- 用 `git archive` 导出**干净提交快照**单独编译验证（不能只在工作区验证，工作区有未提交文件会掩盖问题）。
- 对照仓库内真实头文件逐项核对 API 签名、常量值、字段语义。
- 核对文档（BUILD_GUIDE 等）与代码是否同步。

## 5. 代码迁移经验（URMA-fbthrift 骨架移到独立目录）

把骨架代码从混合的 UMDK 仓库根目录迁移到 `fbthrift-demo` 目录（16 个文件）：

- **已跟踪文件用 `git mv`**：保留 git 历史，status 显示 rename。
- **CMakeLists.txt 全用相对路径**（`${CMAKE_SOURCE_DIR}/include`、`src/demo.cpp`）：目录结构原样保留则无需修改即可 `cmake ..`。
- **文档路径修正**：BUILD_GUIDE.md 中 `cd` 路径 3 处更新 + 项目结构树同步为真实布局（补上之前缺失的文件条目）。
- **全仓校验引用**：头文件平级 `#include "xxx.h"` 由 `include_directories(include)` 解析；确认 UMDK 侧（umdk.spec、README、src/、test/）无对旧位置的引用。

## 6. 真机验证 Checklist（已写入 BUILD_GUIDE.md 3.5 节）

- **Step 0 — 环境就绪**（1 分钟）：内核 ≥ 6.6、`ubcore`/`uburma` 模块已加载、`liburma.so` 存在且 `ldconfig` 能找到。
- **Step 1 — 编译**（2 分钟）：`-DUSE_REAL_URMA=ON`，确认 cmake 输出 `Use Real URMA: ON`。
- **Step 2 — demo 冒烟**（1 分钟）：5 个场景逐项通过；**首行必须打印 `Backend: REAL URMA`**（防止宏没生效白跑 Mock）。
- **Step 3 — benchmark 冒烟**（3 分钟）：小包延迟/大包吞吐+批量/sweep 三条命令；通过标准是 `Errors: 0` 且设备名是真实设备而非 `mock_ub_dev0`。
- **Step 4 — 失败速查表**：5 种典型失败对应处理办法（如 `UB dev should use share jfr` → 代码需 ≥ `d39e6201`）。

## 7. benchmark / demo 使用方式（向后兼容性）

- benchmark 参数全部保留语义不变（`--mode/--payload-size/--qps/--duration/--threads/--batch-size/--inline-threshold/--numa-node/--output/--warmup/--payload-ratio`），仅新增 `--device`（可选默认自动选第一个设备）；sweep 范围 64B~1MB。
- demo：`./demo` → `./demo [dev_name]`，无参行为不变。
- 编译模式：Mock 默认 / `-DUSE_REAL_URMA=ON` 两种。注意真实硬件分支在 Windows 无法编译（urma 头文件依赖 Linux 的 `arpa/inet.h` 等）。
- 实测（Mock 后端）：latency 2 线程 1140 万 QPS；throughput batch=8、sweep、mixed 均正常。

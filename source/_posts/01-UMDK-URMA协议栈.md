---
title: UMDK / URMA 协议栈
date: 2026-12-03 19:36:16
author: 矢量薄荷
categories:
  - 高性能网络
  - RDMA/URMA
tags:
  - RDMA
  - UMDK
  - URMA
description: UMDK / URMA 协议栈
---

## 1. 项目定位

UMDK（Ubiquitous Memory Development Kit）是面向 UB / URMA 的统一内存通信开发套件源码仓库，覆盖用户态驱动、内核态 ubcore、示例工具与性能测试工具。

源码仓库：[atomgit.com/XeonYZhang/umdk](https://atomgit.com/XeonYZhang/umdk)（UMDK / URMA 协议栈，含 fbthrift-demo、rpc-demo、连接管理 Demo 等改造）
技术栈：C / C++20、CMake、GCC / Clang、folly / wangle / fizz / fbthrift、Linux、ARM(aarch64) 与 x86。

## 2. 主要工作内容

### 2.1 fbthrift-demo 对接 URMA（2026-10-08 ~ 10-15）

把仓库中原本“插桩占位”的 fbthrift + folly + URMA demo 改造成可切换后端的真实实现。

核心改动：
- 新增 `urma_backend.h` 作为后端选择层，支持真实 `urma_api.h` 与 Mock 两种模式。
- 重写核心层：`urma_buffer_pool.h`、`simd_serializer.h`、`urma_coro_transport.h`、`folly_io_pool.h`。
- 重写应用层：`demo.cpp`、`benchmark.cpp`、`benchmark_folly.cpp`，同步更新 `CMakeLists.txt` 与文档。
- 编译开关：默认 Mock 后端；`-DUSE_REAL_URMA` 切换真实硬件。
- 增加 clang/clang++ 支持：编译器版本检测（GNU ≥ 11、Clang ≥ 14）、去掉多余 `-fcoroutines`、新增 `ENABLE_NATIVE_ARCH`、新增 `build.sh` 按编译器/构建类型分目录构建、更新 `BUILD_GUIDE.md`。

修复过的真实缺陷：
- `folly_io_pool.h` 的 `allocNode` 池耗尽时把 `nullptr` 传给 `takeOwnership`，属于未定义行为；改为返回 `nullptr` 并沿 `FollyRequestSerializer::serialize` 向上传播为发送失败，避免崩溃。
- 复核结论：folly API 用法正确、零拷贝语义一致、thrift writer 复用正确、未注册内存处理正确、无 freelist / `pool->reset()` 别名问题。
- 遗留：CMake 的 FBTHRIFT 包名 pkg-config 可能存在差异；生产化方向是用自定义 IOBuf 分配 + 生成代码消除拷贝；`ThriftCompactRequestSerializer` 中 `pool_` 成员暂未使用。

双端性能测试的结论（2026-10-14）：
- 单进程 loopback 适合对比三条路径（skeleton / folly / thrift）的序列化与 buffer 管理 CPU 开销。
- 若要衡量真实 RPC 端到端收益，需要双端跨机测试，覆盖反序列化开销、网卡/PCIe 争用、网络时延流水线、服务端收包线程模型。
- 建议分层：第 1 层保留单进程 loopback 测 CPU 开销；第 2 层增加 client/server 跨机测绝对端到端性能。

构建踩坑与修复：
- `liburma not found`：真实 UMDK 头文件布局为 `/usr/include/ub/umdk/urma/`，据此兼容。
- getdeps 风格多组件独立前缀布局（folly / wangle / fizz / fbthrift 同级），新增父目录自动展开并注入 `CMAKE_PREFIX_PATH`、`PKG_CONFIG_PATH`。
- 源码编译安装的 fbthrift 使用老版大写 `FBThriftConfig.cmake`，对四个组件都做大小写双名 `find_package`。
- wangle 的 link interface 引用 `fizz::fizz`，必须在 wangle 之前找到 fizz，并在 `fizz::fizz` 存在时才加载 wangle。
- 相关修复分批推送到远程仓库 `urma-folly-fbthrift` 分支。

### 2.2 URMA 数据路径源码走读（2026-10-14、10-26）

产出文档：`d:/项目/umdk/src/urma/docs/urma-send-write流程分析.md`

覆盖内容：
- 分层架构与 send 路径调用链：`urma_post_jetty_send_wr` → `udma_u_post_sq_wr` → `fill_send_sqe` → doorbell。
- SEND 与 WRITE 的本质差异：
  - SEND 走 jetty id，接收端必须预投递 recv buffer；
  - WRITE 走远端 tid + VA，属于单边操作，对端无感知。
- 接收路径：`udma_u_jfr.c` 的预投递逻辑与 `idx_que` 票据机制。
- 完成路径：`udma_u_jfc.c` 的 CQE → CR 解析、owner bit 空检查、批量 doorbell 优化。
- 两张 Mermaid 时序图：SEND 请求-响应、WRITE 单边写。
- code navigation 速查表。

### 2.3 bondp 代码注释补全（2026-10-26）

- 为 `bondp_cp_tjetty.c` 增加 32 条注释，覆盖 rjetty 扩展编解码、默认/自定义 import 路径展开、unimport 并发安全。
- 采用按源文件分组的并行子代理工作流，每个代理携带目标文件、既有注释风格样例与“只解释机制、不改代码”的约束。
- 剩余 `cp_jetty` 代理部分待补。

### 2.4 rpc-demo 子项目（2026-10-30 起）

在 `umdk/rpc-demo` 下从零搭建 UB/TCP RPC 性能测试 demo，后独立拆分为 `rpc-urma-demo` 仓库，详见 [rpc-urma-demo 项目档案](/2026/12/03/02-rpc-urma-demo/)。

### 2.5 urma_perftest 使用与排障（2026-11-17 起）

- `order_type 4`（NO order）与默认 RM 传输模式互斥：RM 不支持无保序语义，必须切 RC 或 UM，否则在创建 `share_jfr` 阶段失败。
- 长选项拼写错误（如 `page+size` 写成 `page+size` 而非 `page_size`）会触发 `getopt_long` 解析失败，工具直接打印 usage 退出。
- `--tp_aware` 仅支持 UB 设备，非 UB 设备直接报错，且两端必须同时携带，否则配置一致性校验失败。
- `-a16` 最后一档 65536 字节 payload 超出 RTP 线上报文上限，存在挂死风险。

### 2.6 连接管理 Demo 系列（2026-11-17 ~ 12-03）

`ub_event_conn_demo.cpp`、`ub_tcp_conn_demo.cpp`、`ub_event_conn_tuned_demo.cpp`、`ub_event_conn_fast_demo.cpp` 以及 `ub_event_conn_lat_demo`，详见 [URMA 连接管理 Demo](/2026/12/03/03-URMA连接管理Demo/)。

### 2.7 URMA 接口调研

- 没有单接口可枚举本机全部端口 / EID，需组合：`urma_get_device_list` → `urma_query_device` → `urma_get_eid_list` → `urma_create_context` → `urma_get_net_addr_list`。
- `urma_get_eid_by_ip` 只能在已创建的本地 ctx 上查本机 IP 对应的本地 EID，不能通过服务端 IP 查对端 EID。
- 仓库中没有业务调用示例，仅有 fuzz 空指针调用与 UT mock；官方 `urma_sample.c` 与 rpc-demo 均采用带外 TCP 通道交换服务端 EID。

## 3. 关键文件索引

| 文件 | 作用 |
| --- | --- |
| `src/urma/docs/urma-send-write流程分析.md` | SEND / WRITE 数据路径学习文档 |
| `udma_u_jfs.c` | SQE 构造（SEND / WRITE / READ） |
| `udma_u_jfr.c` | 接收预投递、`idx_que` 票据机制 |
| `udma_u_jfc.c` | CQE → CR 解析、owner bit、批量 doorbell |
| `bondp_cp_tjetty.c` | bondp tjetty import/unimport |
| `ub_event_conn_demo.cpp` | 事件驱动建链 / 重连 Demo |
| `ub_tcp_conn_demo.cpp` | TCP+epoll 管理通道对照 Demo |
| `ub_event_conn_tuned_demo.cpp` | 带 README 调用链/时序图的调优版 |
| `ub_event_conn_fast_demo.cpp` | 单会话 fast path 低时延版 |

## 4. 当前状态与遗留

- fbthrift-demo 全量静态一致性检查通过，但受环境限制未在本机完成 Linux 编译验证。
- 连接管理 Demo 的最新改动（fast demo 的 JFR depth 512、独立宏定义）已完成 `git diff --check`，尚未 Linux 编译与设备实测。
- bondp 注释中 `cp_jetty` 代理部分待补。

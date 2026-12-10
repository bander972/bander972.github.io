---
title: 计算机 / 程序员知识库
date: 2026-12-08 15:22:23
author: 矢量薄荷
categories:
  - 工程方法论
  - 索引
tags:
  - 索引
description: 计算机 / 程序员知识库
---

> 来源：本机 Kimi 会话与工作记录（2026-08 ~ 2026-12）中与计算机/编程相关的 12 个会话整理。
> 主题主线：**RDMA / URMA（灵衢 UB）高性能网络 + fbthrift 高性能 RPC 优化**，另有内核排错、环境搭建和若干小项目。

## 目录

| 文档 | 内容 | 来源会话 |
|---|---|---|
| [01-RDMA-ZeroCopy-KernelBypass-基础](/2026/12/08/01-RDMA-ZeroCopy-KernelBypass-基础/) | RDMA 三大实现（IB/RoCE/iWARP）、零拷贝原理、内核 Bypass、Windows 上装 RDMA 网卡实操 | 2026-08-11 |
| [02-URMA-UBCORE-内核机制与排错](/2026/12/08/02-URMA-UBCORE-内核机制与排错/) | dmesg 定位组件方法、URMA/UBCORE EID 校验机制、"cast eid to ubcm failed" 调用链分析 | 2026-08-20 |
| [03-URMA接口调研与fbthrift适配方案](/2026/12/08/03-URMA接口调研与fbthrift适配方案/) | URMA 三层架构与 API 全景、fbthrift 特性、接口可用性矩阵、分层协作设计 | 2026-09-01 |
| [04-高性能RPC性能优化方法论](/2026/12/08/04-高性能RPC性能优化方法论/) | Frontend/Backend/MMIO/PCIe Bound 分析与规避、IOBuf/无锁化/向量化/协程四大优化详解 | 2026-09-01 |
| [05-URMA-fbthrift项目实战经验](/2026/12/08/05-URMA-fbthrift项目实战经验/) | GCC 12 编译修复、UB 设备 shared JFR 硬性约束、代码迁移、提交完整性审查、真机验证 checklist | 2026-09 ~ 2026-10 |
| [06-URMA-perftest多进程压测](/2026/12/08/06-URMA-perftest多进程压测/) | 单设备多进程压测两种模式、端口分配、参数隐含约束 | 2026-09-17 |
| [07-MPI-UCX-UMDK环境搭建](/2026/12/08/07-MPI-UCX-UMDK环境搭建/) | Open MPI 5.0.11 / UCX 1.22.0 / UMDK v26.06.0_CAM 版本信息与编译安装脚本设计 | 2026-10-29 |
| [08-小项目与算法](/2026/12/08/08-小项目与算法/) | 网页扫雷实现原理、离海最远点（Pole of Inaccessibility）算法与纯 numpy 实现 | 2026-09 ~ 2026-10 |
| [09-工具与环境经验](/2026/12/08/09-工具与环境经验/) | Kimi Code 历史记录存储位置、Windows 便携 GCC 工具链获取 | 2026-08-26 |

## 云端 chat 会话分区（2024-04 ~ 2025-11）

> 来源：2026-12-08 经云端 API 拉取的 90 条历史会话（Edge 登录态），技术类约 63 条，按主题归并。证据等级统一为"待验证"。详情见 [04-Kimi应用会话/00-索引与来源](/2026/12/08/00-索引与来源/)。

| 文档 | 内容 |
|---|---|
| [07-C与C++语言基础问答精要](/2026/12/08/07-C与C++语言基础问答精要/) | 指针/内存报错排查、static/extern/命名空间、宏与条件编译、值/引用/右值/移动语义、模板/inline、std::optional、浮点转换 |
| [08-构建工具链与编译排错](/2026/12/08/08-构建工具链与编译排错/) | Makefile/CMake/GCC/Clang/ld、GDB（含调 Python）、gtest、PyTorch 源码编译、git、pip/yum/conda/PyInstaller/SSH |
| [09-PyTorch源码与算子](/2026/12/08/09-PyTorch源码与算子/) | aten 调用链、张量操作与导出、LayerNorm/RMSNorm/Softmax、精度对比/benchdnn、AlphaFold2 注意力 |
| [10-ARM-SIMD与GEMM优化](/2026/12/08/10-ARM-SIMD与GEMM优化/) | NEON/SVE/SME intrinsics、SVE vs NEON、分块 GEMM 原理与调试踩坑、MLAS/ACL |
| [11-Linux系统与网络运维命令](/2026/12/08/11-Linux系统与网络运维命令/) | 文件/进程/网络命令、DHCP/PCIe/虚拟机排障、SSH、NUMA、perf |
| [12-算法题与体系结构学习资料](/2026/12/08/12-算法题与体系结构学习资料/) | 算法题汇总、Top-Down 性能分析、GPU vs CPU、注意力机制概念 |

## 核心知识点速览

- **RDMA 三大特性**：内核旁路（Kernel Bypass）、零拷贝（Zero Copy）、CPU 卸载。延迟从几十 μs 降到 1 μs 以下。
- **URMA 对象模型**：Jetty≈QP、JFS/JFR≈发送/接收队列、JFC≈CQ、Segment≈MR、EID≈GID。
- **UB 设备硬性约束**：必须使用 shared JFR（`urma_create_jfr` + `jetty_cfg.shared.jfr`），否则 `urma_create_jetty` 在真机上失败。
- **fbthrift + URMA 分工**：fbthrift 管控制面（元数据协商、RPC），URMA 管数据面（零拷贝传输），数据面绝不能用 RPC 封装。
- **性能优化铁律**：控制面 RPC 化、数据面 CPU Bypass 化；预分配缓冲区必须落在 `urma_register_seg` 已注册内存内。
- **WR 批量 doorbell 是最重要的单点优化**：batch=16 时单核吞吐 +27%（80 → 101.6 Mops）。
- **GCC 12 兼容性坑**：显式特化内不能用 template-id 声明构造/析构（`~Task<void>()` → `~Task()`）；`posix_memalign` 在 MinGW 不存在，需平台分流。

## 关联 Demo / 源码仓库

**本仓库 demos/ 目录**（已随仓库上传）：
- 内核 Bypass / 零拷贝 demo：[demos/zero-copy-kernel-bypass](https://github.com/bander972/bander972.github.io/tree/main/demos/zero-copy-kernel-bypass)（`zero_copy_demo.c`、`kernel_bypass_demo.c`、`fast_file_server.c`、`demo_concepts.py`、`Makefile`）
- 离海最远点算法：[demos/farthest-from-sea](https://github.com/bander972/bander972.github.io/tree/main/demos/farthest-from-sea)（`farthest_from_sea.py` + 效果图 `farthest_japan.png` / `farthest_france.png` + 地理数据）
- 扫雷游戏：[demos/minesweeper](https://github.com/bander972/bander972.github.io/tree/main/demos/minesweeper)（`index.html` + `server.js`）

**外部源码仓库**（URMA / 高性能通信相关改造）：
- UMDK / URMA 协议栈：[atomgit.com/XeonYZhang/umdk](https://atomgit.com/XeonYZhang/umdk)（含 fbthrift-demo、rpc-demo、连接管理 Demo，含 `BUILD_GUIDE.md` 真机验证 checklist）
- Mercury HPC：[gitee.com/XeonYZhang/mecury-hpc](https://gitee.com/XeonYZhang/mecury-hpc)（Examples / Documentation / Testing）
- UCX：[gitee.com/XeonYZhang/ucx](https://gitee.com/XeonYZhang/ucx)（含 UB 能力评估文档）

---
title: 01 - RDMA / Zero Copy / Kernel Bypass 基础知识
date: 2026-12-08 11:41:46
author: 矢量薄荷
categories:
  - 高性能网络
  - 零拷贝与内核旁路
tags:
  - RDMA
  - 零拷贝
  - 内核旁路
description: 01 - RDMA / Zero Copy / Kernel Bypass 基础知识
---

## 1. RDMA 核心原理

传统 TCP/IP 数据流：`应用层 → Socket API → 内核协议栈 → 网卡 → 网络 → 网卡 → 内核协议栈 → Socket API → 应用层`

RDMA 数据流：`应用层 → Verbs API → RDMA 网卡 → 网络 → RDMA 网卡 → 远程内存`

三大关键特性：

| 特性 | 说明 |
|---|---|
| 内核旁路 | 应用直接通过用户态库（libibverbs）与网卡交互，绕过内核 |
| 零拷贝 | 数据从网卡 DMA 直落用户内存，无内核缓冲区复制 |
| CPU 卸载 | 网络传输完全由 RNIC 处理，几乎不占 CPU |

延迟从几十微秒降到 **1 μs 以下**。

## 2. 三大实现方式

- **InfiniBand（IB）**：原生 RDMA 网络，需专用 IB 网卡+交换机，性能最高成本最高，HPC 主流。
- **RoCE**：RoCEv1 纯二层不可路由；**RoCEv2** 基于 UDP/IP 可路由，是主流方案。网卡如 Mellanox ConnectX 系列，交换机最好支持 PFC/ECN 流控。
- **iWARP**：基于 TCP/IP，兼容性好但性能受 TCP 限制，用得少。

## 3. 通信操作类型

- **Send/Recv**：双边操作，接收方需先 Post Receive Buffer。
- **RDMA Write / Read**：单边操作，远程 CPU 完全不参与。
- **Atomic**（CAS / Fetch-and-Add）：分布式锁等同步原语。

## 4. Verbs API 核心概念

- **QP（Queue Pair）**：发送队列+接收队列
- **CQ（Completion Queue）**：完成队列
- **MR（Memory Region）**：注册内存，获得 lkey/rkey
- **PD（Protection Domain）**：资源隔离

典型应用：AI 训练（GPUDirect RDMA）、分布式存储（Ceph/NVMe-oF）、数据库、MPI。

## 5. Zero Copy 的本质

一句话：**数据在内存里只停留一次，源端内存直送网卡，网卡直落目标内存，全程无中间复制。**

RDMA 零拷贝的实现步骤：

1. **Pin 内存**：`ibv_reg_mr()` 注册用户态内存，物理页被锁定防 swap，建立虚拟→物理/IOVA 映射。
2. **获得 Key**：返回 lkey（本地）/rkey（远程），即内存访问凭证。
3. **网卡直接 DMA**：发送时从这块内存取，接收时直接写进这块内存，无内核 buffer、无 memcpy。

### 与内核"零拷贝"技术的区别

| 机制 | 本质 | 限制 |
|---|---|---|
| `sendfile()` | 文件页缓存直接拷到 socket buffer，省一次用户态↔内核拷贝 | 仍走内核协议栈 |
| `splice()` | 管道缓冲区做页映射转移 | 两端须为 pipe/socket |
| **RDMA Zero Copy** | 网卡 DMA 直读/直写用户内存，内核完全不碰数据 | 需注册内存+RDMA 网卡 |

关键区别：**内核零拷贝省的是"用户态和内核态之间的拷贝"，数据仍在内核里流转；RDMA 零拷贝是数据根本不进内核。**

GPU Direct RDMA 是极致形式：RNIC 通过 PCIe P2P DMA 直接读写 GPU 显存，CPU 和系统内存都不参与。

## 6. Windows PC 上实现 RDMA 实操

### 硬件选择（NVIDIA/Mellanox ConnectX 系列）

| 型号 | 速率 | 二手参考价 |
|---|---|---|
| ConnectX-3 / CX3 Pro | 10/40GbE | ¥100-300，便宜但老 |
| ConnectX-4 / CX4 Lx | 25/50/100GbE | ¥300-800，性价比之选 |
| ConnectX-5 | 100GbE | ¥500-1200 |
| ConnectX-6 | 100/200GbE | ¥1000+ |

注意：区分 **VPI 版**（IB+以太网）和 **EN 版**（仅以太网，做 RoCE 买 EN 更便宜）；需 PCIe x8/x16 插槽。

### 系统支持现状（关键约束）

| 系统 | 支持情况 |
|---|---|
| Windows Server 2016/2019/2022 | ✅ 完整支持（SMB Direct、RoCE、NDK） |
| Windows 10/11 桌面版 | ⚠️ 极有限：无 SMB Direct、无完整用户态 RDMA Verbs、WSL2 无法直通网卡 |
| Linux | ✅ 完美支持，RDMA 主战场 |

### Windows Server 安装步骤

1. 装 NVIDIA **WinOF-2** 驱动，重启。
2. PowerShell（管理员）：
   ```powershell
   Install-WindowsFeature -Name FS-SMBDirect,Data-Center-Bridging
   Get-NetAdapterRdma
   Enable-NetAdapterRdma -Name "以太网 2"
   ```
3. RoCEv2 需交换机支持 **PFC**，否则拥塞丢包：
   ```powershell
   Enable-NetQosFlowControl -Priority 3
   New-NetQosPolicy "SMB" -NetDirectPortMatchCondition 445 -PriorityValue8021Action 3
   ```
4. 验证：`Get-SmbMultichannelConnection` 看 `RdmaCapable=True`；用 `nd_write_bw` 与 Linux 端 `ib_write_bw` 对测。

### Windows 10/11 桌面版现实路径

最实际方案：VMware/Hyper-V 创建 Linux 虚拟机，**PCIe 直通**把 ConnectX 网卡给虚拟机，Linux 里装 MLNX_OFED 获得完整 RDMA 能力。或者仅把网卡当高速以太网卡用（10/25GbE 普通驱动即可接近线速）。

## 7. 内核 Bypass / 零拷贝 Demo

完整源码已上传 GitHub：[demos/zero-copy-kernel-bypass](https://github.com/bander972/bander972.github.io/tree/main/demos/zero-copy-kernel-bypass)，交付了 5 个文件：

| 文件 | 内容 | 环境 |
|---|---|---|
| `zero_copy_demo.c` | mmap / sendfile / splice 零拷贝对比 | Linux |
| `kernel_bypass_demo.c` | io_uring / AF_XDP / 批处理演示 | Linux |
| `fast_file_server.c` | 零拷贝+内核优化+内存池文件服务器 | Linux |
| `demo_concepts.py` | 跨平台概念演示 | 任意 |
| `Makefile` | 一键编译 | Linux |

拷贝次数对比：传统 read/write 4 次拷贝+4 次上下文切换；mmap 3 次；sendfile 2 次+2 次切换；splice **0 次 CPU 拷贝**。

内核 Bypass 手段：**io_uring**（mmap 共享内存队列批量提交 I/O）、**AF_XDP**（网卡 DMA 直接写用户态内存，零系统调用）、**DPDK**（HugePage+无锁环形缓冲，可达 100Gbps）。

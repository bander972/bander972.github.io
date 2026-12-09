---
title: 03 - URMA 接口调研与 fbthrift 适配方案
date: 2026-12-08 11:42:51
author: 矢量薄荷
categories:
  - 高性能网络
  - RPC 与 FBThrift
tags:
  - RDMA
  - RPC
  - FBThrift
description: 03 - URMA 接口调研与 fbthrift 适配方案
---

## 1. URMA 是什么

URMA（Unified Remote Memory Access）是 openEuler 灵衢（UnifiedBus）体系的核心通信库，属于 **UMDK**（Unified Memory Development Kit）的一部分。设计目标：统一内存语义抽象，屏蔽底层硬件差异（RDMA 网卡、CXL、NVLink 等）。

**三层架构**：
- **管理面**：设备发现、资源初始化、连接管理、生命周期
- **控制面**：创建/销毁通信对象（Jetty、Segment），建立传输连接
- **数据面**：高性能数据传输（单边、双边、原子操作）

### 核心对象与 RDMA Verbs 对应关系

| URMA 对象 | 类比概念 | 作用 |
|---|---|---|
| Jetty | QP（Queue Pair） | 通信端点 |
| JFS / JFR | Send / Receive Queue | 发送 / 接收队列 |
| JFC | CQ | 完成队列 |
| JFCE | Completion Event Channel | JFC 事件通知通道 |
| Segment | MR | 已注册内存区域 |
| UBVA | RDMA Virtual Address | 统一总线虚拟地址 |
| EID | LID/GID | 端点标识符 |
| TP | Transport Path | 传输路径 |

### API 分类汇总

**管理面**：`urma_init/uninit`、`urma_get_device_list/free_device_list`、`urma_get_device_by_name`、`urma_query_device`、`urma_get_eid_list/free_eid_list`、`urma_create_context/delete_context`

**控制面**：
- Jetty：`urma_create/delete_jetty`、`urma_import/unimport_jetty`、`urma_bind/unbind_jetty`、`urma_modify/query_jetty`、`urma_create/delete_jetty_grp`
- 队列：`urma_create/delete_jfc/jfs/jfr/jfce`
- Segment：`urma_register/unregister_seg`、`urma_import/unimport_seg`
- 异步控制面：`urma_import/unimport_jetty_async`、`urma_bind/unbind_jetty_async`、`urma_create/delete_notifier`、`urma_wait/ack_notify`

**数据面**：`urma_post_jetty_send_wr`（WRITE/READ/SEND/原子）、`urma_post_jetty_recv_wr`、`urma_poll_jfc`、`urma_rearm_jfc`、`urma_wait_jfc`、`urma_ack_jfc`

**Opcode**：`URMA_OPC_WRITE`（单边写）、`URMA_OPC_READ`（单边读）、`URMA_OPC_SEND`（双边）、原子操作（CAS、Fetch-and-Add）

**传输模式**：`URMA_TM_RC`（Reliable Connected）等，按硬件能力扩展。

## 2. fbthrift 核心特性

FBThrift 是 Meta 基于 Apache Thrift 演化的高性能 RPC 框架（2014 重新开源）：

| 特性 | 说明 |
|---|---|
| 完全异步 C++ Server | 基于 folly 事件驱动，单线程多并发 |
| folly::IOBuf 链式缓冲区 | 类似 sk_buff/mbuf，天然支持零拷贝和分段数据 |
| THeader 协议 | 类 HTTP Header，支持每请求动态压缩、自定义元数据，向后兼容 |
| 乱序响应 | 解决队头阻塞，长短请求混合延迟可降近 50% |
| cpp2 代码生成器 | 更高效的序列化代码 |
| jemalloc 集成 | 线程本地缓存分配缓冲区，避开 glibc malloc 全局锁 |
| C++ 静态反射 | 编译期元数据，泛型优化 |
| 动态压缩决策 | 按消息大小和拓扑自动选择 |

性能亮点：cpp2+THeader 后部分服务延迟降低达 50%；CPU-bound 服务 QPS 比传统 Thrift 提升至少 20%。

## 3. fbthrift 适配 URMA：接口可用性矩阵

核心思路：**fbthrift 负责控制面和轻量 RPC（IDL、序列化、路由、异步回调），URMA 负责数据面零拷贝传输**。分层协作，不是互相替换。

| URMA 接口类别 | 是否适合 fbthrift 封装 | 说明 |
|---|---|---|
| 管理面（init/device list/create_context） | ❌ 不适合 | 本地资源初始化，无远程交互 |
| 控制面—元数据交换（Jetty ID/Token/EID/Segment 信息） | ✅ 高度适合 | fbthrift 作控制通道协商元数据 |
| 控制面—本地资源操作（create_jetty/register_seg） | ⚠️ 部分适合 | 创建是本地操作，但参数可经 RPC 从远端获取 |
| 控制面—异步导入/绑定 | ✅ 适合协作 | RPC 触发异步操作，notifier 回调结果 |
| 数据面—WR 提交 | ❌ 不适合 | 热路径必须用户态直接下发，绕过 RPC 开销 |
| 数据面—完成轮询 | ❌ 不适合 | 需紧密轮询/事件驱动，RPC 封装引入不可接受延迟 |
| 查询类 API（query_device/jetty/tp_attr） | ✅ 适合 | 作监控/管理接口暴露 |
| 地址解析（get_eid_by_ip/get_ip_by_eid） | ✅ 适合 | 天然适合 Thrift Service lookup |

**结论**：fbthrift 是 URMA 的**控制面增强 + 元数据协商通道**；数据面保留原生 verbs 调用。"控制面 RPC + 数据面 Verbs" 混合模式。

## 4. 双方需要的改动方向

### fbthrift 侧

1. **自定义 URMATransport 层**（Transport 可插拔）：小消息（<4KB）用 SEND+INLINE；大消息用 RDMA WRITE/READ + 预注册内存池。可借鉴 HatRPC 的 Direct-WriteIMM / Chained-Write-Send 协议减少 MMIO。
2. **IOBuf ↔ URMA SGE 零拷贝对接**：IOBuf 链直接映射为 `urma_sge_t[]`，前提是 IOBuf 底层内存来自 `urma_register_seg` 注册区域。
3. **THeader 扩展携带 RDMA 控制信息**：`rdma_payload_addr`/`rkey`（单边操作交换地址密钥）、`rdma_hint`（延迟/吞吐优先）、`rdma_inline_threshold`。
4. **异步模型对齐**：URMA 的 jfce 暴露 fd 注册到 folly EventBase；URMA 完成事件 → EventBase 唤醒 → Promise/Executor 回调。
5. **乱序响应 × 乱序 JFC**：两者结合彻底消除队头阻塞，适合 KV 存储、参数同步等混合负载。

### URMA 侧

1. **高性能内存池**：`urma_register_seg_from_buf` 支持注册已有内存（jemalloc hugepage），支持 DMA-Buf/Hugetlb。
2. **Inline 小消息优化**：`flag.bs.inline_flag = 1`，数据嵌入 WQE，省一次 DMA 事务。
3. **批量完成事件**：`urma_poll_jfc(jfc, BATCH_SIZE, cr_array)` 批量 poll 减少系统调用和 MMIO。
4. **传输路径动态选择**：按 hint 选延迟模式（Busy Poll+Inline）或吞吐模式（Event Poll+批量 RDMA）。
5. **NUMA 亲和**：worker 线程与 NIC NUMA 绑定，Segment 分配支持 NUMA 节点指定。

### 联合优化（Co-Design）

| 优化点 | 做法 | 收益 |
|---|---|---|
| 序列化零拷贝 | Compact Protocol 直接序列化进 URMA 注册内存 | 消除多级拷贝 |
| CPU 旁路数据路径 | payload 走 RDMA WRITE（单边），控制头走 SEND | 大数据传输 CPU 占用≈0 |
| 连接池与 Jetty 池对齐 | client 连接池复用 Jetty | 降低建链开销 |
| 自适应协议切换 | 按 payload 大小/并发度切 Inline/Send/Write/Read | 全场景最优 |
| 请求批处理 | RPC batching + WR chaining | 减少 PCIe MMIO |

## 5. 参考资源

- UMDK/URMA 仓库：https://atomgit.com/openeuler/umdk （GitHub 镜像 openeuler-mirror/umdk）
- URMA API 文档：https://docs.openeuler.org/zh/docs/24.03_LTS_SP4/unifiedbus/unifiedbus/urma/
- fbthrift：https://github.com/facebook/fbthrift
- HatRPC 论文：SC'21《Hint-Accelerated Thrift RPC over RDMA》
- Mooncake 社区：Kunpeng 平台将 URMA 集成到 Mooncake Transfer Engine 用于大模型 KV Cache 传输（400Gbps 场景），可参考其 `UbTransport` + `UrmaEndpoint` 设计模式。

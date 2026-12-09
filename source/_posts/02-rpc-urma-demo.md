---
title: rpc-urma-demo（UB / TCP RPC 性能测试）
date: 2026-12-03 19:36:25
author: 矢量薄荷
categories:
  - 高性能网络
  - RPC 与 FBThrift
tags:
  - RDMA
  - RPC
  - 性能测试
description: rpc-urma-demo（UB / TCP RPC 性能测试）
---

## 1. 项目定位

从 `umdk/rpc-demo` 子目录拆分出的独立仓库，用于基于 UB（URMA）与 TCP 的 RPC Echo 性能对比测试。

- 源码仓库：[atomgit.com/XeonYZhang/umdk](https://atomgit.com/XeonYZhang/umdk)（`rpc-demo` 子目录，后 `git subtree split` 拆分为独立分支）
- 技术栈：C++20、CMake、URMA API、POSIX socket、epoll

## 2. 功能矩阵

| 维度 | 支持范围 |
| --- | --- |
| 可执行文件 | `rpc_client`、`rpc_server` |
| 传输 | `tcp`、`ub` |
| 模式 | `send`（SEND/RECV）、`write`（WRITE/READ） |
| payload | 最小消息、256 B、4 KiB、64 KiB、1 MiB（UB 自动裁剪超限档位） |
| outstanding | 1、2、4、8、16、32、64 |
| 指标 | P50 / P95 / P99 / P99.9、RPS、Gbps、CPU 使用率 |
| 输出 | 表格 / `--json` |
| 部署 | 单机自环、双节点（`--server-ip` / `--host` / `--client-only`） |
| 网卡 | `--bind-ip`、`--local-ip`、`--eid-idx` |

## 3. 架构要点

### 3.1 管理通道

最终方案为 **TCP 带外管理**：
1. 客户端与每个 worker 线程先建立 TCP 连接；
2. 交换 `UbConnInfo`（EID、UASID、注册内存信息、jetty id、slot_size / slot_count）；
3. 关闭 TCP socket；
4. 业务流量全部走 UB 数据面。

曾实现过 `--mgmt-proto ub` 带内管理（公知 RM jetty 交换建链信息、`--peer-eid` 手动指定对端），后于 2026-11-02 全部删除，统一改为 TCP 带外，移除约 700 行带内代码及 `--mgmt-proto`、`--peer-eid` 参数。

### 3.2 服务端模型

- 每线程独立创建 URMA context。
- 不再预创建固定数量 jetty；通过 TCP accept 完成带外握手后进入数据面服务。
- 支持多客户端并发接入，按连接计数，全部客户端结束后自动退出（200 ms 轮询）。
- 修复 printer 线程在 URMA 初始化失败时的 `terminate` 隐患。

### 3.3 客户端模型

- UDP 无；TCP 模式使用 **独立接收线程 + 发送线程**，避免“先填满发送窗口再统一读响应”造成的双端死锁。
- `shutdown` 唤醒机制保证异常场景下两线程均可退出。
- TCP 启用 `TCP_NODELAY` 关闭 Nagle，并修复 TCP 0 字节空消息被误判的问题。
- UB 控制连接保持到全部测试跑完，再统一关闭通知服务端退出。

## 4. 关键里程碑

| 日期 | 事件 |
| --- | --- |
| 2026-10-30 | 在 `umdk/rpc-demo` 下创建完整 demo（源码、CMakeLists、build.sh、run_test.sh） |
| 2026-10-30 | 修复 UB 客户端 SEND_RECV 完成数翻倍、服务端 slot 生命周期不一致 |
| 2026-10-31 | 修复 `transport_ub.h` 编译问题：atomic/mutex 不可拷贝、GNU 指定初始化告警、`const char*` 转换 |
| 2026-10-31 | 修复 `common.h` 中 `CpuUsage::end` 成员变量与成员函数重名 |
| 2026-11-02 | `git subtree split` 生成独立仓库分支并推送 |
| 2026-11-02 | 定位 5 个阻断问题（见第 6 节） |
| 2026-11-02 | 实现并随后删除 UB 带内管理，统一 TCP 带外 |
| 2026-11-03 | 修复 TCP 收发死锁；脚本支持自动遍历 2 传输 × 3 模式 |
| 2026-11-09 | 多网卡选路（URMA 走 141.61.x，TCP 走 192.168.x） |
| 2026-11-16 | 解决 subtree 谱系不一致导致的 non-fast-forward，完成推送 |

## 5. 实测数据（4 线程、64 KiB、单机自环，2026-10-15）

| 方案 | 请求数 | QPS | 吞吐 | P50 | P99 |
| --- | --- | --- | --- | --- | --- |
| TCP baseline | 1 M | 51,836 | 27.187 Gbps | 55,540 ns | 141,100 ns |
| URMA benchmark | 1.98 M | 208,899 | 109.524 Gbps | 8,520 ns | 24,660 ns |

统计口径差异：TCP 统计完整 RTT，URMA 当时统计单边投递完成时间，不能直接等价对比。严格对齐需统一为一端发出到收到响应的完整往返。

## 6. 曾定位的 5 个阻断问题（2026-11-02）

1. SEND 超过 64 KiB 时静默挂起。
2. 客户端 `in_flight` 双重递减导致下溢。
3. slot 生命周期竞争。
4. UB 服务端只能服务单客户端。
5. 无条件链接 URMA，导致纯 TCP 构建失败。

## 7. 已知限制

- UB 单条消息 wire 上限 65536 B，实际可用 payload 65480 B（扣除 56 B RPC 头）。
- URMA 实测最大约 34 Gbps，远低于 `urma_perftest` 的 50 GB/s；结构性差距来自 64 KiB 消息上限、逐字节 fill/verify 的 CPU 瓶颈、请求-响应往返语义。
- 框架尚未触及硬件极限；大 payload 放开与跳过校验的优化经确认暂不实施。

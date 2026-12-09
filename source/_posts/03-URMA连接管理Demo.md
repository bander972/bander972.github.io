---
title: URMA 连接管理 Demo 系列
date: 2026-12-03 19:36:34
author: 矢量薄荷
categories:
  - 高性能网络
  - RDMA/URMA
tags:
  - RDMA
  - URMA
  - Demo
description: URMA 连接管理 Demo 系列
---

## 1. 定位

> 源码仓库：[atomgit.com/XeonYZhang/umdk](https://atomgit.com/XeonYZhang/umdk)（连接管理 Demo 位于仓库内，含 `ub_event_conn_*.cpp` 系列文件）

一组 A/B 对照实验：**数据面完全相同**，只对比管理通道的实现代价与收益。

| Demo | 管理通道 | 数据面 | 定位 |
| --- | --- | --- | --- |
| `ub_event_conn_demo.cpp` | URMA 公知 RM jetty + JFCE 中断事件 | RC + bind，忙轮 / hybrid | 事件驱动建链主版本 |
| `ub_tcp_conn_demo.cpp` | TCP + epoll_wait | 同上 | 传统方案对照组 |
| `ub_event_conn_tuned_demo.cpp` | 事件驱动 | 同上 | 带 README 调用链/时序图的调优版 |
| `ub_event_conn_fast_demo.cpp` | 事件驱动 | 单会话 fast path | 低时延极限版 |
| `ub_event_conn_lat_demo` | 事件驱动 | 同上 | 时延对比（曾用于与 perftest 对比） |

## 2. 建链机制

- 使用**静态三元组公知 jetty** 寻址：EID + UASID + jetty id。
- 通过 RM 模式动态 WR 寻址，不依赖预共享客户端 jetty id。
- 握手不是 TCP 三次握手，而是基于公知 RM jetty 的 **REQ → ACK 两次控制面消息交换**：
  1. 双方在消息中交换 RC jetty 与 RX seg 信息；
  2. 完成 import 和 bind；
  3. 直接进入数据面 ping-pong。
- `attempt` 字段用于过滤旧会话的迟到 ACK，重连完全复用这套握手逻辑。
- 控制面必须使用 RM / CTP 且不 bind，这是底层硬件约束。

## 3. 连接模式参数

| 参数 | 取值 | 说明 |
| --- | --- | --- |
| `--conn-mode` | `evt` / `busy` / `wait` | `evt` 定时等待；`busy` 忙轮；`wait` epoll 永久等待（不忙轮、无超时） |
| `--hybrid` | 开关 | 数据面先忙轮，耗尽后进入中断等待兜底，忙时保时延、闲时保 CPU |
| `--hb-ms` | 默认 600 | 心跳间隔，超时阈值为 3 × hb-ms |
| `--warmup` | 次数 | 预热，避免首包抖动污染统计 |
| `--inline` | 字节 | inline 数据长度 |
| `--cpu` | 核号 | CPU 亲和性绑定 |
| `--sq-depth` | 深度 | fast demo 发送队列深度对照 |
| `--peer-eid` / `--peer-uasid` / `--ctrl-jetty-id` | - | 跨节点三元组配置 |
| `--peer-ip` / `--port` | - | TCP 管理通道寻址 |

`--conn-mode wait` 中仍保留重连退避与心跳节拍两处定时等待，否则 demo 会失效。

## 4. 心跳、断链与重连

- **无独立定时器线程**。客户端在 `ecd_ping_once` 中测量完整 16 B ping-pong 往返耗时，默认超时 3 × `--hb-ms`（默认 600 ms）。
- 断链感知覆盖多条路径：RC flush CR、jetty 异步事件、心跳超时、TCP recv EOF / send EPIPE。
- 客户端存活、服务端死亡：
  1. 销毁 RC 数据面，进入 `PH_CONNECT`；
  2. 周期性向公知 RM jetty 发送 `CONN_REQ` 并等待 ACK；
  3. 失败后退避 500 ms 重试；
  4. 服务端复活后重新握手、进入 ping-pong 预热、恢复心跳；
  5. 进程不主动退出。
- 客户端死亡时服务端不主动重连，仅在空闲超时后回收会话（`max(15000 ms, 4 × hb_ms)`）。
- 服务端进入 echo 阶段前必须补挂常驻控制面 RQE，否则客户端重发的 `CONN_REQ` 无法被接收，两端状态永久不一致。

## 5. tuned_demo 的 README

已补充四类 Mermaid 图：
- 调用链；
- 总体流程图；
- 建链时序图；
- 数据面与断链重连时序图。

并区分两条数据路径：普通 echo 从 RX buffer 回传；`--send-lat` 使用固定 TX buffer。

## 6. fast_demo 的四项优化（2026-11-27）

针对 256 B RC/RTP 场景时延劣于 `urma_perftest` 的问题，定位瓶颈在通用管理循环而非 RC 通道本身：
1. 单会话 fast path，去掉每包会话链表遍历；
2. 移除每包 `memcpy`；
3. 改用 cycle 计数精简测量路径（aarch64 用 `cntvct_el0`，其他架构回退 `steady_clock`）；
4. SEND 完成倒计时 + 新增 `--sq-depth`。

后续将数据面参数拆为独立宏：`ECD_DATA_JFC_DEPTH`、`ECD_DATA_JFR_DEPTH`、`ECD_DATA_POST_LIST`、`ECD_DEFAULT_SQ_DEPTH`，控制面 JFC/JFR 保持不变。JFC 512、JFR depth 512、post list 256。

## 7. 运行足迹与诊断

- 两个 demo 的所有中文运行时打印已替换为英文（2026-11-24）。
- 排障日志统一前缀 `[ub-hs]`，输出到 stderr，避免干扰 stdout 结果表。
- 辅助函数 `ub_eid_str`、`ub_jid_str` 把 EID 格式化为 32 位十六进制、jetty 结构展开，便于两端逐字段比对。
- 服务端启动时同时打印两种 EID 格式（`urma_admin show -a` 的 IPv6 格式与 demo 双 hex 格式），客户端可直接粘贴任意一种。

## 8. 当前状态

- `ub_event_conn_fast_demo.cpp` 的最新参数调整已完成 `git diff --check`，尚未 Linux 编译与双节点实测。
- 跨节点 RC 数据面 ping 超时的根因已定位并完成代码修改，待复测验证。

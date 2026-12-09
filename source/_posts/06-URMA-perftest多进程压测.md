---
title: 06 - URMA perftest 单设备多进程压测
date: 2026-12-08 11:44:58
author: 矢量薄荷
categories:
  - 高性能网络
  - RDMA/URMA
tags:
  - RDMA
  - 性能测试
  - 压测
description: 06 - URMA perftest 单设备多进程压测
---

> 依据：URMA User Guide §6.4.1、QuickStart §4.2、urma_perftest 源码（`perftest_mgmt_tcp.c`、`perftest_parameters.c`）。

## 1. 文档关键依据

1. **资源按进程隔离**：一个进程创建的资源总和（硬件 doorbell 寄存器、Jetty、Segment 等）与其他进程相互隔离；**Jetty 为进程独享**。所以多进程压测 = 启动多个 `urma_perftest` 进程，各自 `urma_create_context`，共用同一设备（`-d` 指定同一 ubep 设备）。
2. **进程间靠端口区分**：管理通道用 TCP socket，默认端口 21115（`-P` 指定）；client 按 `pair_num` 依次连接 `port, port+1, …, port+pair_num-1`（源码第 231 行）。多进程必须分配不同端口避免冲突。
3. **`--pair_num`（多对模式）**：server 端设为 client 个数，client 端设为 server 个数；设置后自动修改 jetty 数目保持一致（`jettys` 被强制设为 `pair_num`，`perftest_parameters.c:1127`）。

## 2. 两种实现方式

### 方式一：单 server 进程 + N 个 client 进程（推荐）

```bash
# 服务端：1 个进程等待 4 个 client，jetty 自动扩为 4
urma_perftest send_bw -d bonding_dev_0 -s 65536 -n 50000 -p 1 --pair_num 4

# 客户端：4 个进程各自独立，均连服务端 21115
for i in 0 1 2 3; do
  urma_perftest send_bw -d bonding_dev_0 -s 65536 -n 50000 -p 1 -S <server_ip> --pair_num 1 &
done
wait
```

### 方式二：N 对完全独立的 perftest 进程（每对独立端口）

```bash
BASE=21115
for i in $(seq 0 3); do
  P=$((BASE + i * 10))
  urma_perftest write_bw -d bonding_dev_0 -s 65536 -n 50000 -p 1 -P $P &                 # server_i
  urma_perftest write_bw -d bonding_dev_0 -s 65536 -n 50000 -p 1 -S <server_ip> -P $P &  # client_i
done
wait
```

## 3. 注意事项（参数隐含约束）

- `-J` 多 jetty **仅带宽测试可用**，时延测试配置会报错；单进程多流可用 `-J jettys` + `--enable_sync_stream` 代替多进程。
- jetty 总数上限受 `/sys/class/ubcore/udmaxx/max_jetty` 芯片规格限制；多 jetty/多进程还消耗管控面 TP 资源，压测规模需在上限以内。
- 各进程内存注册（Segment）、Hugepage（`--hugepage_size`）独立计算，注意整机内存。
- 压测时长：`-D <秒>` 或 `-n <迭代次数>`（二者冲突）；持续观察用 `-y` infinite 模式周期打印带宽。
- 传输模式 `-p`：0=RM（默认）、1=RC、2=UM。
- 入门最小示例（QuickStart §4.2）：`urma_perftest send_bw -d bonding_dev_0 -s 2 -n 10 -I 128 -p 1`（服务端/客户端各一条），先跑通单进程再扩展多进程。

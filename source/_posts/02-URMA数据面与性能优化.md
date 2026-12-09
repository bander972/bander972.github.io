---
title: URMA 数据面与性能优化
date: 2026-12-03 19:36:58
author: 矢量薄荷
categories:
  - 高性能网络
  - RDMA/URMA
tags:
  - RDMA
  - 数据面
  - 性能优化
description: URMA 数据面与性能优化
---

## 1. 数据面基本结构（ping-pong）

```
client:  post SEND (TX buffer)  ──────────────►  server: recv CR
                                                     │ 立即补 RQE
client:  recv CR ◄──────────────  server: post SEND (RX→TX 或固定 TX buffer)
     │ 立即补 RQE
     └─ 下一轮
```

关键点：必须在**收到接收完成 CR 后立刻预填下一条 RQE**，再执行回包发送，保证对端 RQE 始终就绪，避免 RNR 尖刺污染最大 RTT。

## 2. 优化清单

| 优化项 | 做法 | 收益 |
| --- | --- | --- |
| RQE 补充时序 | 收到 CR 后立即预填下一条 RQE，再回包 | 消除 RNR 重试尖刺 |
| 数据面 SEND completion | 关闭 `complete_enable`，仅控制面和服务端回包路径保留 | 少一条无用 CQE，减少分支开销 |
| 收发 buffer | 拆分独立 rx / tx buffer，分别注册 DMA | 避免 CPU 与 DMA 争用同一缓存行 |
| WR 复用 | 预装配 WR 描述符，循环复用 | 减少每包构造开销 |
| JFC 深度 | 控制面 32，数据面 512（2 的幂） | 匹配并发，避免 CQE 环过大导致 cache/TLB 命中率下降 |
| JFR 深度 / post list | JFR depth 512，post list 256 | 抗突发，降低 RNR |
| 忙轮停止检查 | 忙轮循环内检查 `g_stop` | Ctrl-C 可正常退出 |
| 预热 | `--warmup` 固定次数 | 排除首包抖动 |
| inline | `--inline` 配置，自动截断到设备上限 | 小包降低拷贝与门铃开销 |
| CPU 亲和 | `--cpu` 绑核 | 降低跨核迁移抖动 |
| 单会话 fast path | 去掉每包会话链表遍历 | 降低管理开销 |
| 精简测量 | cycle 计数替代每包时钟读取 | 降低测量开销 |
| 移除 memcpy | 零拷贝路径 | 降低 CPU |

## 3. 队列深度配置经验

- 控制面 JFC 深度 32：控制面并发低，过大反而降低 cache 命中。
- 数据面 JFC 深度 512：2 的幂，匹配高并发。
- 数据面 JFR depth 512、post list 256。
- 发送队列深度可通过 `--sq-depth` 做对照测试。
- 数据面参数应拆成独立宏（`ECD_DATA_JFC_DEPTH`、`ECD_DATA_JFR_DEPTH`、`ECD_DATA_POST_LIST`、`ECD_DEFAULT_SQ_DEPTH`），与控制面解耦。

## 4. 多 outstanding 与接收池

- 服务端接收池深度必须与 `max_outstanding` 解耦，推荐 `min(256, 4 × max_outstanding)`。
- 若两者绑定，高 outstanding + 小 payload 突发时 JFR 会被抽干，触发 RNR 重试，p99 延迟可飙升至 262 ms。

## 5. UB 模式共享 JFR 的两个硬规则

1. **不能假设接收 buffer 序号与请求 slot 序号一一对应**，必须用 `rsp_hdr.req_id` 匹配响应，否则出现大量 `data_corrupt`。
2. **RC/RTP 数据面接收路径只支持共享 JFR 上投递的 RQE**。若服务端把 ping-pong 接收 RQE 投到私有 jetty 绑定的独立 RQ，硬件收包后找不到匹配 RQE 会直接丢弃并上报 TP 级 AE，服务端永远收不到数据面 CR。

## 6. 错误恢复

- `cr status=2` 后必须及时清理 slot 状态并重新投递接收 buffer，否则 JFR 漏光、jetty 进入错误态，后续所有 post 操作全部失败。
- 全量关闭 SEND completion 时，udma 发送队列消费者索引只在 poll 到 send CQE 时推进，`ci` 会恒为 0 导致队列判满溢出；需按固定周期（如每 64 条）补一次 SEND completion。
- `urma_create_jfc/jfr/jetty` 失败后直接返回会残留已创建对象，失败路径必须统一调用 plane destroy 完整回收。
- 创建对象前必须显式清零 `errno`，否则失败日志会打印上一次操作的残留错误码，误导根因定位。

## 7. 事件模式注意事项

- 事件等待唤醒后 rearm 必须传入实际返回的 `ev` 对象，而不是错误的 JFC 句柄；否则共享 JFCE 场景下被唤醒的 JFC 永久收不到事件，直接卡死。
- 客户端探测阶段持续向不可达对端投递 RM RQE 但不消费对应 send CR，会导致控制面 JFR 累积打满并触发 `post recv failed`。send CR 命中时应直接跳过不消费 RQE，仅 recv CR 命中后才置空 `ctrl_rqe`。
- 服务端进入 echo 阶段后若无常驻控制面 RQE，客户端重发的 `CONN_REQ` 永远无法接收，必须在进入 echo 前补挂常驻 RQE。

## 8. 消息大小与带宽

- UB 单条消息 wire 上限 65536 B，扣除 56 B RPC 头后 payload 上限 65480 B。
- `urma_perftest` 对 inline 长度做硬校验，超过设备 `max_jfs_inline_len` 直接报错退出；`ub_event_conn_fast_demo` 会自动截断到设备上限并静默适配。
- 当前设备 inline 上限为 208 B，因此“标称支持 256 B inline”时，256 B 包实际仍走非 inline 路径。
- payload 增大时 RPS 下降属于正常物理规律，瓶颈转为 Gbps 带宽；大 payload 档位的 Gbps 仍在上升。

## 9. CPU 占用

- 忙轮询主循环无阻塞/退避时，多线程 CPU 利用率按核数线性累加，4 线程可达 300%+，这是真实占用而非计量错误。
- 若需要低 CPU，使用 `evt` 模式或 `--hybrid`：忙轮耗尽后进入中断等待兜底。

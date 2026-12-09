---
title: 专题：URMA 内核排障与 perftest 多进程压测
date: 2026-12-07 10:20:31
author: 矢量薄荷
categories:
  - 高性能网络
  - RDMA/URMA
tags:
  - RDMA
  - 性能测试
  - 排错
description: 专题：URMA 内核排障与 perftest 多进程压测
---

> 来源：Kimi 桌面端 work 会话「dmesg报错组件定位 / EID 分析」（08-20）、「URMA 单设备多进程压测」（09-17），以及 10-09 提交审查中对 shared JFR 的核对。
> 定位：URMA 的故障大多落在三个面——**内核 EID 管理面、jetty/JFR 资源面、perftest 工具面**。本篇按这三个面组织。
> 说明：源码行号来自会话中的检索，**会随内核版本漂移**，引用前用 `grep -n` 复核。

---

## 一、EID 面：invalid eid 与 cast eid to ubcm failed

### 1.1 两个 EID 的区别

| | 报错里的 EID | 端口实际 EID |
| --- | --- | --- |
| 例 | `0000:0000:0001:0200:0010:0000:df00::0200` | `:::40:10:0:dfdf:2` |
| 来源 | 用户态/配置下发 | 驱动从硬件读取或自动生成 |
| 状态 | 被 ubcore 校验拒绝 | 正常识别为 port eid |

**关键认知**：EID 是 128 bit，但**不是任意 128 bit 都能当 URMA EID**。ubcore 会校验地址类型/前缀/保留位；"格式看着像 IPv6"不等于合法。

### 1.2 `cast eid to ubcm failed` 的调用链

```
ubcore_dispatch_mgmt_event()            drivers/ub/urma/ubcore/ubcore_device.c  (~2155)
  └─ ubcore_update_eidtbl_by_idx()      先更新设备 EID 表
  └─ ubcore_call_cm_eid_ops()           drivers/ub/urma/ubcore/net/ubcore_cm.c (~33)
       └─ g_eid_ops(...)                函数指针，未注册时报 "not registered yet!"
            └─ ubmad_ubc_eid_ops()      drivers/ub/urma/ubcore/ubcm/ub_mad.c (~256)
                 └─ ubmad_check_eid_in_dev()   (~147)
                      遍历 dev->eid_table.eid_entries，memcmp(EID) + 比对 eid_index
                      找不到 → 返回 -1 → 上层打印 "cast eid to ubcm failed"
```

**触发条件**：`eid_index == 0`（primary EID）才走这条通知路径。

**两类根因**：

1. **EID 确实不在设备表**：`update_eidtbl_by_idx` 阶段就失败（如 invalid eid），但 mgmt event 仍被投递，UBCM 侧检查时自然找不到。
2. **时序/隔离问题**：表更新成功但 UBCM 检查时视图不一致（并发、netns）。

### 1.3 排查动作（按顺序）

```bash
# 1) 看报错前后 5 行，重点找前一行 "Eid is not in dev, dev_name: ..., eid: ..."
dmesg | grep -i -E "urma|ubcore|ubcm|eid" -C 5

# 2) 看端口实际 GID/EID（对照合法格式）
cat /sys/class/infiniband/<dev>/ports/<port>/gids/*

# 3) 在源码里确认打印点（行号会变，用字符串定位）
grep -rn "cast eid to ubcm failed" drivers/ub/urma/ubcore/

# 4) 确认下发路径：是配置工具传错，还是驱动生成
```

**判读**：如果第 1 步能看到 `Eid is not in dev`，说明问题在"表里没有"，往**下发/配置**查；如果只看到 `cast eid to ubcm` 而没有前一行，往**并发/命名空间**查。

> openEuler `OLK-6.6` 与 anolis `devel-6.6-ub` 共享同一套 URMA/ubcore 基底，路径与调用链一致；差异要以实际分支为准。

---

## 二、资源面：UB 设备必须用 shared JFR

这是最容易"Mock 通过、真机必挂"的一条。

**约束来源**：`urma_cp_api.c` 明确 UB 设备禁止非共享 JFR（`UB dev should use share jfr!`）；`urma_perftest` 也是先 `urma_create_jfr` 再挂 `jetty_cfg.shared.jfr`。

**错误写法**：

```c
jetty_cfg.flag.value = 0;          // URMA_NO_SHARE_JFR
urma_create_jetty(ctx, &jetty_cfg, &jetty);
// → 真机：create_jetty 直接失败；Mock：能过
```

**正确写法**：

```c
urma_create_jfr(ctx, &jfr_cfg, &jfr);
jetty_cfg.shared.jfr = jfr;
jetty_cfg.flag.bs.share_jfr = URMA_SHARE_JFR;
urma_create_jetty(ctx, &jetty_cfg, &jetty);
// 生命周期：先删 jetty，再删 jfr
```

**工程教训（比这条约束更值钱）**：

> 如果 Mock 后端不模拟"UB 拒绝非共享 JFR"，那么 Mock 通过就是**假安全**。
> 正确做法是让 Mock **复刻硬件约束**——会话后续正是这么改的，于是 Mock 下也能提前暴露该类错误。

---

## 三、工具面：perftest 单设备多进程压测

### 3.1 为什么"多进程"能压同一张卡

- URMA 资源**按进程隔离**：「一个进程创建的资源总和（doorbell、Jetty、Segment）与其他进程相互隔离」「Jetty 为进程独享」。
- 所以多进程压测 = 起 N 个 `urma_perftest` 进程，各自 `create_context`，`-d` 指同一设备。

### 3.2 两种组织方式

**方式一：单 server + N client（推荐，用 `--pair_num`）**

```bash
# server：等 4 个 client，jetty 自动扩为 4
urma_perftest send_bw -d bonding_dev_0 -s 65536 -n 50000 -p 1 \
    --pair_num 4 --seg_pre_jetty

# client：4 个进程，各 pair_num=1
for i in 0 1 2 3; do
  urma_perftest send_bw -d bonding_dev_0 -s 65536 -n 50000 -p 1 \
      -S <server_ip> --pair_num 1 --seg_pre_jetty &
done
wait
```

**方式二：N 对完全独立（每对独立端口）**

```bash
BASE=21115
for i in $(seq 0 3); do
  P=$((BASE + i*10))
  urma_perftest write_bw -d bonding_dev_0 -s 65536 -n 50000 -p 1 -P $P &
  urma_perftest write_bw -d bonding_dev_0 -s 65536 -n 50000 -p 1 -S <ip> -P $P &
done
wait
```

### 3.3 参数之间的硬约束（踩过才知道）

| 现象 | 原因 | 处理 |
| --- | --- | --- |
| `multiplayer mode, seg_pre_jetty must be true` | `pair_num>1` 时源码强制校验（`perftest_parameters.c` around 1576） | 两端都加 `--seg_pre_jetty`（每 jetty 独立 segment，防共享内存互相覆盖） |
| 多人模式跑时延报错 | 强制 `jettys_pre_jfr = 1` | 时延场景接受该默认，或改用单进程多 jetty |
| `-J` 多 jetty 时延报错 | `-J` 仅带宽测试可用 | 时延用单 jetty；要并发用多进程 |
| 端口冲突 | 管理通道 TCP 默认 21115，client 按 `pair_num` 连 `port, port+1, …` | 多组测试时每组分配不同 `-P` |
| 16c 起不来 | jetty 总数受 `/sys/class/ubcore/udmaxx/max_jetty` 与管控面 TP 上限约束 | 降并发或错峰 |
| 内存不够 | 每进程 Segment/HugePage 独立计算 | 按进程数核算整机内存 |

其他有用参数：`-p`（0=RM 默认 / 1=RC / 2=UM）、`-D <秒>` 或 `-n <迭代>`（二者冲突）、`-y` infinite 周期打印、`-F` 频率漂移告警、`-I` inline 长度。

### 3.4 双端并发梯度脚本的设计

会话产出了 `scripts/urma_multiproc_perf.sh`（191 行），默认跑 1c→2c→4c→8c→16c：

| 设计点 | 做法 | 解决的问题 |
| --- | --- | --- |
| 自动补参数 | server `--pair_num=N`，client 每进程 `--pair_num=1`，两端 `--seg_pre_jetty` | 避免"少一个参数直接退出" |
| 就绪探测 | client 用 `/dev/tcp/<ip>/<port>` 轮询（默认 120s 超时） | 避免 server 没起好就 connect 失败 |
| 日志归档 | `./urma_perf_logs/<test>_<ts>/N<x>c/` 分进程保存 | 事后能算聚合带宽 |
| 聚合 | 从各 client 日志的 `BW average` 行求和 | 一张表看扩展性 |
| 透传 | `-x "-l 8 --enable_credit"` | 不把脚本写死 |

输出形如：

```
#concurrency  agg_bw_MBps  agg_bw_Gbps  logs
1             3560.12      3.477        .../N1c
2             7121.45      6.954        .../N2c
```

**使用纪律**：两端 `-t -s -n/-D -p -I` 必须完全一致，否则同步阶段失败；先 server 后 client。

---

## 四、三个面的故障速查

| 面 | 症状 | 首查 |
| --- | --- | --- |
| EID | `invalid eid`、`cast eid to ubcm failed` | 前一行 `Eid is not in dev`；端口 GID 对照 |
| 资源 | `UB dev should use share jfr`、create_jetty 失败 | jetty 配置是否 shared JFR；生命周期顺序 |
| 工具 | `seg_pre_jetty must be true`、端口占用、16c 失败 | perftest 参数约束表；max_jetty/TP 上限 |

---

## 五、证据等级

| 结论 | 等级 |
| --- | --- |
| EID 格式/校验差异 | 可推理（源码检索分析） |
| `cast eid to ubcm failed` 调用链 | 可推理（行号未复核） |
| shared JFR 为 UB 硬约束 | 可推理（perftest/cp_api 行为一致） |
| perftest 多进程资源隔离 | 可推理（文档 + 源码） |
| `seg_pre_jetty`/`jettys_pre_jfr` 强制 | 可推理（源码校验点） |
| 脚本语法与结构 | 已验证（`bash -n`）；**未在真机跑** |

---

## 六、可迁移的四条

1. **报错是结论，不是原因**。`invalid`/`failed` 往上找"谁判定的、判定输入是什么"。
2. **Mock 必须复刻硬件的拒绝行为**，否则测试通过是负资产。
3. **工具的报错先读源码校验点**。perftest 的很多"报错"其实是参数互斥，不是环境坏。
4. **压测要先算上限再压**。jetty 上限、TP 上限、内存上限，任一不够，曲线都会在某个并发点突然塌。

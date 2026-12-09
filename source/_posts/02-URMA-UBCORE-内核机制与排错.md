---
title: 02 - URMA / UBCORE 内核机制与排错
date: 2026-12-08 11:42:12
author: 矢量薄荷
categories:
  - 高性能网络
  - RDMA/URMA
tags:
  - RDMA
  - URMA
  - 内核
  - 排错
description: 02 - URMA / UBCORE 内核机制与排错
---

## 1. dmesg 报错如何定位是哪个组件

排查方法速查：

| 场景 | 方法 |
|---|---|
| 普通报错 | 看日志前缀模块名（`[ 1.23] iwlwifi 0000:02:00.0: ...` → Intel 无线网卡驱动） |
| 没前缀的裸消息 | `dmesg -x` / `--decode` 看 facility 和级别 + 关键字搜索 |
| 崩溃 / Call Trace | 直接看 `[模块名]` 和函数名，如 `my_driver_probe+0x55/0x100 [my_driver]` |
| systemd 环境 | `journalctl -k -b -o short-monotonic` 保留更多上下文 |
| 不确定归属 | `grep -rn "错误字符串" linux/drivers/` 或查 https://elixir.bootlin.com |

常见关键字 → 组件：`iwlwifi/ath10k/rtw88`=无线网卡；`i915/amdgpu/nouveau`=显卡；`snd_/hdaudio`=声卡；`xhci_hcd`=USB；`nvme/sd/scsi`=存储；`thermal/ACPI`=温控电源；`OOM killer`=内存不足。

## 2. URMA/UBCORE 的 EID 机制

### Invalid EID vs Port EID 的区别

实际案例：`urma|ubcore` 报 `0000:0000:0001:0200:0010:0000:df00::0200` 是 invalid eid，而另一台设备显示 `port eid :::40:10:0:dfdf:2`。

| | Invalid EID | Port EID |
|---|---|---|
| 来源 | 用户态通过 urma 接口下发的 EID，UBCORE 校验失败 | 网卡驱动/UBCORE 从硬件读取或自动生成 |
| 合法性 | ❌ 前缀/类型不符合 UBCORE 预期（非 link-local `fe80::`、非标准 EUI-64） | ✅ 驱动认可 |
| 处理方向 | 检查配置工具下发的 EID 是否符合该网卡 GID 格式 | 无需处理，可作正确格式参考 |

EID 虽是 128bit，但不是任意 IPv6 格式都合法：内核校验地址族标识、子网类型、保留位；RoCEv1 期望 IB GID 格式（子网前缀+GUID），RoCEv2 期望 IPv4/IPv6 可路由映射。

### 排错命令

```bash
# 查看端口实际生效的 EID/GID
cat /sys/class/infiniband/<device>/ports/<port_num>/gids/*
# 看 urma/ubcore 报错上下文
dmesg | grep -i -E "urma|ubcore|eid" -C 5
```

## 3. "cast eid to ubcm failed" 打印定位（openEuler OLK-6.6 源码分析）

**打印位置**：`drivers/ub/urma/ubcore/ubcore_device.c` 约 2155 行，`ubcore_dispatch_mgmt_event()` 函数内。

**触发条件**：**只在 `eid_index == 0`（primary EID）时**才会调用 `ubcore_call_cm_eid_ops()` 通知 UBCM，返回非 0 即打印该错误。

### 完整调用链

| 层级 | 文件 | 函数 | 作用 |
|---|---|---|---|
| 触发点 | `ubcore/ubcore_device.c` | `ubcore_dispatch_mgmt_event()` | 管理事件分发（EID_ADD/EID_RMV） |
| Dispatcher | `ubcore/net/ubcore_cm.c:33` | `ubcore_call_cm_eid_ops()` | 通过函数指针 `g_eid_ops` 调用已注册的 CM EID ops；未注册时返回 `-EINVAL` |
| 实际处理 | `ubcore/ubcm/ub_mad.c:256` | `ubmad_ubc_eid_ops()` | 先调 `ubmad_check_eid_in_dev()` 校验 |
| 校验函数 | `ubcore/ubcm/ub_mad.c:147` | `ubmad_check_eid_in_dev()` | 遍历设备 EID 表做 `memcmp` + eid_index 匹配，找不到返回 -1 |

### 根因

`ubmad_check_eid_in_dev()` 在设备 EID 表中找不到匹配 EID，两种典型场景：

1. **时序/并发问题**：`ubcore_dispatch_mgmt_event()` 先 `ubcore_update_eidtbl_by_idx()` 更新 EID 表，再通知 UBCM；更新与检查之间存在并发、时序或 netns 隔离问题时校验失败。
2. **EID 确实无效**：EID 在更新阶段就失败（invalid eid），但上层仍触发了 mgmt event，UBCM 侧检查时该 EID 不存在于表中。

### 进一步定位

该打印**前一行**会有 `ubcm_log_err` 输出的 `Eid is not in dev, dev_name: xxx, eid: ..., eid_index: ...`，直接给出失败的 EID 值。

### 备注

`kunpengcompute/anolis-cloud-kernel` 的 `devel-6.6-ub` 分支与 openEuler `OLK-6.6` 共享同一套华为 UB 统一总线框架代码基底，文件路径和调用链完全一致，可本地验证：`grep -rn "cast eid to ubcm failed" drivers/ub/urma/ubcore/`。

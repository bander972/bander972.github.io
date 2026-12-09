---
title: URMA 核心概念与建链
date: 2026-12-03 19:36:49
author: 矢量薄荷
categories:
  - 高性能网络
  - RDMA/URMA
tags:
  - RDMA
  - URMA
  - 建链
description: URMA 核心概念与建链
---

## 1. 对象模型

| 对象 | 作用 |
| --- | --- |
| device | URMA 设备，如 `udmac0d1e2` |
| EID | 端点标识，URMA 的网络地址 |
| UASID | 用户地址空间 ID，内核为进程分配 |
| context | 设备上下文，业务操作的入口 |
| jetty | 队列对抽象，含 JFS（发送）与 JFR（接收） |
| JFC | 完成队列，承载 CQE / CR |
| JFCE | 完成事件，用于中断等待 |
| seg | 注册内存段 |
| TP | 传输路径，含 RC / RM / UM / CTP / RTP |

## 2. 关键传输模式

| 模式 | 特点 | 典型用途 |
| --- | --- | --- |
| RM | 动态 WR 寻址，支持公知 jetty | 控制面、握手 |
| RC | 面向连接，需 import + bind | 数据面 |
| UM | 无连接 | 特定场景 |
| CTP | 控制类传输 | 控制面 |
| RTP | 数据类传输 | 数据面 |

约束：RM 模式不支持 `order_type 4`（NO order）的无保序语义，必须切 RC 或 UM，否则创建 `share_jfr` 失败。

## 3. EID 的两种展示格式

`urma_admin show -a` 输出 IPv6 格式，例如 `xxxx:xxxx:...`；demo 按主机序打印双 64 位 hex，例如 `0002010000000000:000200df00001000`。

两者只是**字节序不同**，不是分配错误。判断 EID 是否正常不能只看格式，要以 `urma_admin` 与两端日志逐字段比对为准。

跨节点传参时，`--peer-eid` 的解析顺序必须：
1. 先调用库标准 `urma_str_to_eid` 识别 IPv6；
2. 失败再回退解析 demo 自定义双 hex。

否则 IPv6 字符串会被 `%llx:%llx` 误读。

## 4. 建链三要素与流程

跨节点建链依赖三元组：**EID + UASID + jetty id**。

典型流程（TCP 带外管理）：
1. 服务端创建 context、注册内存、创建 RC jetty，打印本地 EID / UASID / jetty id；
2. 客户端建立 TCP 连接，交换 `UbConnInfo`（含 slot_size、slot_count、注册内存信息）；
3. 客户端 `import public jetty`；
4. 双方 bind；
5. 关闭 TCP，进入数据面。

带内管理方案（已弃用）：
- 服务端创建公知 RM jetty（固定 id 段）；
- 客户端向公知 jetty 发 `CONN_REQ`；
- 服务端回 ACK 并携带 RC jetty 信息；
- 需显式传 `--peer-eid`、`--peer-uasid`、`--ctrl-jetty-id`。

## 5. 为什么 URPC 仍需带外通道

URPC 只封装 RDMA 传输层，仍需要外部机制交换 `umq_bind_info`。官方 URPC 示例与连接建立工具都显式使用 TCP，因此纯 UB 带内引导无法完全消除带外通道。

`urma_perftest --mgmt-proto ub` 的做法可借鉴：
- 使用公知固定 server jetty id；
- 硬件在接收完成事件中填充 `remote_id`，避免预共享客户端 jetty id；
- 前提是所有端点使用 eid0。

## 6. EID / 端口查询接口

没有单接口直接枚举本机全部可用端口与 EID，需要组合调用：

```
urma_get_device_list
  → urma_query_device
  → urma_get_eid_list
  → urma_create_context
  → urma_get_net_addr_list
```

- `urma_get_eid_list` 出参传空会导致 UB 初始化失败。
- `urma_get_eid_by_ip` 只能在已创建的本地 ctx 上查询**本机 IP 对应的本地 EID**，无法通过传入服务端 IP 查询对端 EID。
- 跨节点 EID 交换必须走带外或自定义控制面。

## 7. 跨节点常见错误与含义

| 现象 | 含义 | 处理 |
| --- | --- | --- |
| `import public jetty failed, errno=11` | EAGAIN，三元组校验不通过 | 显式传 `--peer-uasid 0` 对齐内核真实值 |
| `create jfc failed, errno=110` | ETIMEDOUT，内核下发硬件创建命令后等设备响应超时 | 设备/驱动异常，不是缺 sudo；权限问题会立即返回 EPERM/EACCES |
| 控制面握手成功但数据 ping 超时 | 首个数据面 SEND 无法完成 TP 建立 | 从 `dev_cap.priority_info` 动态选择支持 RTP 的优先级档位，不能硬编码 `URMA_MAX_PRIORITY` |
| RC 数据面无回包、内核报 TP 级 AE | 服务端接收 RQE 投放到私有 jetty 的独立 RQ | RC/RTP 快路径只识别共享 JFR 上的 RQE，必须绑到共享 JFR |
| 跨节点 TP 信息交换失败 | UB 设备无独立 tpsa/uvs 用户态进程 | 依赖平台 `scbus-daemon` 服务，确认其已启动 |
| `unbind_jetty hasn't been done` | import jetty 未显式 unbind 的兜底清理提示 | 不是根因，不影响链路诊断 |

## 8. 本地 EID 查询代码示例

```cpp
urma_context_t *ctx = nullptr;
// 1. 先创建本地 context
// urma_create_context(dev, eid_index, &ctx);

urma_eid_t local_eid{};
urma_status_t st = urma_get_eid_by_ip(ctx, "192.168.1.10", &local_eid);
if (st != URMA_SUCCESS) {
    // 查询失败：IP 不属于本机网卡或 ctx 无效
}
```

注意：该接口不能用于查服务端 EID。

---
title: ubs-mem（用户态内存服务）
date: 2026-12-03 19:36:37
author: 矢量薄荷
categories:
  - 高性能网络
  - RDMA/URMA
tags:
  - RDMA
  - 内存服务
description: ubs-mem（用户态内存服务）
---

## 1. 项目定位

`ubs-mem` 是一个用户态内存服务工程，不是 ubcore 内核模块。详见 [atomgit.com/XeonYZhang/umdk](https://atomgit.com/XeonYZhang/umdk)。

## 2. 模块与命名

| 命名前缀 | 说明 |
| --- | --- |
| `mxm_` | 内存管理核心，含 `mxm_lease`（租约）、`mxm_shm`（共享内存） |
| `ubsm_` | ubs-mem 服务本体 |
| `rack_mem_` | 机架级内存管理 |
| `ubs_` | 通用服务组件 |
| `dlock_utils` | 分布式锁工具 |
| `ptracer` | 进程追踪 |
| `ubse` | UB 服务相关模块 |

## 3. 对话记录

2026-08-20：检索 `ubmad_ubc_eid_ops` 与 `ubcore_dispatch_mgmt_event` 是否存在于该仓库。

结论：
- 两个函数在 `ubs-mem` 中均无匹配。
- 从命名风格判断，`ubcore_dispatch_mgmt_event`、`ubmad_ubc_eid_ops` 属于 **ubcore 内核模块**，不在用户态服务中。
- 用户态服务的命名前缀为 `mxm_`、`ubsm_`、`rack_mem_`、`ubs_`，可作为后续跨仓库搜索的判别依据。

## 4. 待补充

该项目的对话较少，仅完成一次函数检索。后续若继续开发，可补充：
- 模块依赖关系；
- 构建与部署方式；
- 与 ubcore / URMA 的交互边界。

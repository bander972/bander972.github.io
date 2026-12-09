---
title: 07 - MPI / UCX / UMDK 环境搭建
date: 2026-12-08 11:44:58
author: 矢量薄荷
categories:
  - 高性能网络
  - 环境搭建
tags:
  - MPI
  - UCX
  - UMDK
description: 07 - MPI / UCX / UMDK 环境搭建
---

## 1. 版本信息（2026-10 时点最新 tag）

| 项目 | 版本 | 源码位置 |
|---|---|---|
| Open MPI | v5.0.11 | 本地 `ompi` 目录 |
| UCX | v1.22.0 | 本地 `ucx` 目录 |
| UMDK | v26.06.0_CAM | 本地 `umdk` 目录 |

均为浅克隆（shallow clone），HEAD 已核对到指定 tag，已拉取所需子模块。

## 2. 编译安装脚本设计

脚本位置：本地 `build-scripts/` 目录（`build.sh` + `env.sh`）。

**构建原则**：
- UCX 和 Open MPI 安装到**本地前缀**（不污染系统），Open MPI 显式启用该 UCX。
- UMDK 按官方 `umdk.spec` 构建 RPM；**默认只构建 RPM、不修改系统**，系统安装只在显式 `UMDK_INSTALL=1` 时执行。
- 使用独立构建目录和安装目录，避免污染源码树。

**使用流程**（Linux 目标机，源码根目录）：

```bash
cd build-scripts
chmod +x build.sh

# 安装编译依赖（需要 root/sudo）
./build.sh deps
./build.sh deps-umdk

# 依次构建三个项目
./build.sh all

# 加载环境
source ./env.sh
ucx_info -v
mpirun --version
```

**默认输出位置**：
- UCX：`_install/ucx`
- Open MPI：`_install/openmpi`（已配置为使用上述 UCX）
- UMDK RPM：`_build/umdk-rpmbuild/RPMS/`

**UMDK 系统安装**（确认目标是 openEuler kernel 6.6 + UB 硬件后）：

```bash
UMDK_INSTALL=1 ./build.sh umdk
```

`env.sh` 负责配置 `PATH`、动态库路径和 `pkg-config` 环境。

**经验**：脚本在 Windows 上做了 Bash 语法检查、帮助输出检查、环境变量加载检查，但未实际编译（ShellCheck 未装）；真正编译需在 Linux 目标机执行。

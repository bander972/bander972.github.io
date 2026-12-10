---
title: 鲲鹏 HPC 加速软件栈全景：从算子库到应用的三层体系
date: 2026-12-10 10:50:00
author: 矢量薄荷
categories:
  - 高性能计算
  - 鲲鹏软件栈
  - 索引
tags:
  - 鲲鹏
  - HPC
  - 软件栈
  - KuTACC
  - kpex
  - AlphaFold2
description: 鲲鹏 HPC 三层加速软件栈全景：KuTACC 算子库 → kpex PyTorch 扩展 → AlphaFold2 应用，本系列索引页。
cover: /covers/cover9.webp
---

> 本系列来自三个可复核的开源仓库（均含本人提交记录）：
> - **KuTACC**（算子库层）：[gitee.com/XeonYZhang/kutacc](https://gitee.com/XeonYZhang/kutacc)
> - **kunpeng-extension-for-pytorch / kpex**（框架扩展层）：[gitee.com/XeonYZhang/kunpeng-extension-for-pytorch](https://gitee.com/XeonYZhang/kunpeng-extension-for-pytorch)
> - **AlphaFold2 优化版**（应用层）：[gitee.com/XeonYZhang/alphafold](https://gitee.com/XeonYZhang/alphafold)
>
> 定位：不是逐行翻译 README，而是把"三个仓库怎么拼成一套能跑的鲲鹏 HPC 加速栈"讲清楚——每一层解决什么问题、层间接口长什么样、踩过哪些坑。

---

## 一、为什么要搞一套自己的软件栈

鲲鹏（Kunpeng）是基于 ARM 架构的服务器处理器。把一个原本跑在 Intel Xeon + GPU 上的深度学习推理任务搬到鲲鹏 CPU 上，会撞上三件事：

1. **指令集不一样**：Intel 有 AVX512 / AMX-BF16，鲲鹏是 ARM NEON/SVE，PyTorch 官方二进制里针对 x86 的优化在这上面收益为零甚至负收益；
2. **算子没适配**：Transformer 类模型（attention、LayerNorm、softmax）的算子在官方 PyTorch 里走的是通用实现，没有针对鲲鹏向量化宽度做调优；
3. **应用是现成的**：像 AlphaFold2 这种科研应用，不可能为了换平台就把整个推理流水线重写一遍——你只能在"应用 ↔ 框架"之间插入一层适配。

这套软件栈的分层就是对着这三个问题来的：

| 层 | 仓库 | 解决的问题 | 典型接口 |
| --- | --- | --- | --- |
| **算子库** | KuTACC | Transformer 算子的鲲鹏向量化实现 | C++ 库 `-lkutacc` |
| **框架扩展** | kpex | 把算子库挂进 PyTorch，提供 Python 替换 API | `kpex.tpp.alphafold.kpex_alphafold(model, cfg)` |
| **应用** | alphafold | 用 kpex 跑通 AlphaFold2 全流水线 | MPI 多进程 + 核绑定 rankfile |

数据流是自上而下的：应用调用 kpex 的 Python API → kpex 把模型里的算子替换成调 KuTACC 的版本 → KuTACC 在鲲鹏上跑向量化算子。**三层各管一段，互不越界**——这是这套栈能维护、能演进的关键设计。

---

## 二、三层各自做什么

### 1. KuTACC —— 算子库层（最底层）

全称 **K**unpeng **U**nifined **T**ransformer **A**ccelerated **C**ompute **C**omponent（库）。一句话定位：**高效实现 Transformer 模型推理在鲲鹏处理器上的执行**。

它是一个 C++ 静态/动态库，用 HPCKit 里的**毕昇编译器（Bisheng）**和 **KUPL（Kunpeng Unified Performance Library）**构建。对外暴露的是 C++ 接口，应用方通过 `target_link_libraries(yourapp PRIVATE ${KUTACC_LIB})` 链接进来。

这一层的关键工程问题不是"算子怎么写"，而是**库怎么发布**：ABI 版本管理、SO 兼容性、用 stdc++ 还是 libc++ 构建。详见 [KuTACC 源码剖析：构建、ABI 与动态库设计](/2026/12/10/14-KuTACC源码剖析与ABI设计/)。

### 2. kpex —— 框架扩展层（中间层）

全称 **kunpeng-extension-for-pytorch**，缩写 kpex。它不重写 PyTorch，而是作为一个**扩展包**挂在官方 PyTorch 旁边，依赖鲲鹏的 **KML（Kunpeng Math Library）**和 KuTACC。

核心思路是**算子替换（operator replacement）**：不改应用代码，但在模型加载后、推理前，把模型里某些算子的前向实现替换成调 KuTACC 的版本。代表接口：

```python
import kpex
model = kpex.tpp.alphafold.alphafold.kpex_alphafold(model, model_config)
# model 里的部分算子已被替换为鲲鹏优化版本，之后正常 forward 即可
```

这一层要解决的工程问题：怎么和官方 PyTorch 共存（`-stdlib=libc++` 编译冲突）、怎么用 `pip install --editable` 做开发态、怎么把 kudnn（Kunpeng DNN）改名后保持向后兼容。详见 [kpex：在鲲鹏上扩展 PyTorch 的算子替换实践](/2026/12/10/15-kpex-PyTorch算子替换实践/)。

### 3. AlphaFold2 —— 应用层（最上层）

这是 DeepMind AlphaFold2 的一个**开源 CPU 推理实现**（原始版本把 Haiku/JAX 翻译成了 PyTorch，主打 Intel Xeon + AVX512/AMX 加速）。本仓库在这个基础上做了**鲲鹏适配**：

- 用 kpex 的 `kpex_alphafold` 替换算子；
- 把单进程推理改成 **MPI 多进程**，配 rankfile 做**核绑定（core binding）**；
- 加了**核隔离场景**下的调优脚本；
- 改了 MPI 初始化接口（从 `kpex._C.mpi.initialize` 到 `kpex._C.mpi.comm_init`）。

这一层要解决的工程问题：数据流水线怎么并行、rankfile 怎么把进程钉到核上、AMBER 弛豫和 PSI-BLAST 怎么串进全链路。详见 [AlphaFold2 多进程推理优化：MPI + 核绑定 + 数据并行](/2026/12/10/16-AlphaFold2多进程推理与核绑定/) 和 [AlphaFold2 CPU 推理全链路：从 PSI-BLAST 到 AMBER 弛豫](/2026/12/10/17-AlphaFold2-CPU推理全链路/)。

---

## 三、本系列文章导航

| # | 文章 | 层 | 重点 |
| --- | --- | --- | --- |
| 14 | [KuTACC 源码剖析：构建、ABI 与动态库设计](/2026/12/10/14-KuTACC源码剖析与ABI设计/) | 算子库 | build.sh / CMake / 毕昇 / ABI / SO 兼容 |
| 15 | [kpex：在鲲鹏上扩展 PyTorch 的算子替换实践](/2026/12/10/15-kpex-PyTorch算子替换实践/) | 框架扩展 | 安装 / KML / kudnn / 算子替换 API |
| 16 | [AlphaFold2 多进程推理优化：MPI + 核绑定 + 数据并行](/2026/12/10/16-AlphaFold2多进程推理与核绑定/) | 应用 | rankfile / 核隔离 / 数据流水线并行 |
| 17 | [AlphaFold2 CPU 推理全链路：从 PSI-BLAST 到 AMBER 弛豫](/2026/12/10/17-AlphaFold2-CPU推理全链路/) | 应用 | JAX→PyTorch / AVX512 / AMBER / PDB 评估 |

> 建议阅读顺序：本文（全景）→ 14（底层库）→ 15（中间层）→ 16/17（应用层）。先建立"三层各管什么"的全景，再逐层下钻，否则容易陷在某一层的细节里出不来。

---

## 四、可复核性说明

本系列所有技术结论都可回溯到三个仓库的**提交记录和文件**，不是凭空总结：

- KuTACC 的 ABI / stdc++ 构建结论来自 `include/`（`add ABI version to ensure SO compatibility`）和 `src/`、`test/`（`!33 基于stdc++库编译kutacc`）的提交；
- kpex 的安装参数和 `kpex_alphafold` 接口来自 `README.md` 的"安装教程 / 接口说明"和 `kpex_example/`（`增加优化接口使用用例`）；
- AlphaFold2 的多进程 / 核绑定结论来自 `rankfile32core`、`rankfile64core`、`run_multiprocess_infer.py`、`psi_run_af2.sh`（`增加AF2核隔离场景下调优代码`）和 `run_psi_af2.py`（MPI 接口改名提交）。

三个仓库在 [关于页](/about/) 也能找到链接。如果后续仓库内容有更新，以仓库实际文件为准。

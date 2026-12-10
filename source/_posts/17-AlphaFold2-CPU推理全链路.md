---
title: AlphaFold2 CPU 推理全链路：从 PSI-BLAST 到 AMBER 弛豫
date: 2026-12-10 10:54:00
author: 矢量薄荷
categories:
  - 高性能计算
  - 生物计算
  - 算法
tags:
  - AlphaFold2
  - PSI-BLAST
  - AMBER
  - AVX512
  - AMX
  - CPU推理
  - JAX
  - PyTorch
description: AlphaFold2 CPU 推理全链路：PSI-BLAST 检索、Haiku/JAX 到 PyTorch 翻译、JIT 推理、AMBER 弛豫、PDB 评估，以及鲲鹏/Intel 指令集映射。
cover: /covers/cover13.webp
---

> 仓库：[gitee.com/XeonYZhang/alphafold](https://gitee.com/XeonYZhang/alphafold)
> 系列导航：[鲲鹏 HPC 软件栈全景](/2026/12/10/13-鲲鹏HPC软件栈全景/)
> 上一篇：[AlphaFold2 多进程推理优化：MPI + 核绑定 + 数据并行](/2026/12/10/16-AlphaFold2多进程推理与核绑定/)
>
> 本文从"流水线"视角串起 AlphaFold2 CPU 推理的整条链路：数据进来 → MSA 检索 → 推理 → 弛豫 → 评估，以及这条链路上每个环节的工程考量。

---

## 一、全链路一览

AlphaFold2 的 CPU 推理不是"一个模型 forward"，而是一条流水线。本仓库的文件名就勾勒出了这条链路：

```
序列输入
  │
  ├─ run_psi_af2.py        # PSI-BLAST / MSA 检索
  ├─ run_multiprocess_pre  # 多进程预处理（特征提取）
  │
  ├─ run_modelinfer_pytorch_jit.py   # PyTorch JIT 推理
  ├─ run_multiprocess_infer          # 多进程推理（Evoformer + 结构模块）
  │
  ├─ run_amber.py / one_amber.sh     # AMBER 弛豫
  └─ run_pdb_eval.py                # PDB 评估（pLDDT 等）
```

这条链路的每一环都有讲究。下面按链路顺序讲。

---

## 二、PSI-BLAST 与 MSA 检索

### 为什么推理之前要先检索

AlphaFold2 的核心创新之一是**用同源序列的 MSA（多序列比对）作为进化信号**。模型不是只看单条序列，而是看"这条序列在整个蛋白质数据库里有哪些同源序列、它们怎么比对"——这个比对（MSA）蕴含了哪些位点保守、哪些位点共进化。

所以推理前必须先做**序列检索**：拿输入序列去数据库（UniRef / BFD / Mgnify 等）里搜同源序列，做多重比对。这一步用的是 **PSI-BLAST**（Position-Specific Iterated BLAST），比普通 BLAST 更敏感，能找到远缘同源。

### 本仓库的工程考量

`run_psi_af2.py` 是跑 PSI-BLAST 的入口。它的关键工程点不在 BLAST 本身，而在它**和多进程 / MPI 的关系**（见[上一篇](/2026/12/10/16-AlphaFold2多进程推理与核绑定/)）：

- 多进程场景下，多个进程同时跑 PSI-BLAST，要避免数据库检索的资源竞争（数据库 IO 是瓶颈）；
- PSI-BLAST 是 CPU 密集的**预处理阶段**，正好和推理阶段做流水线并行。

> 性能特征：PSI-BLAST 检索在整个流水线里常常是**占比最大的耗时**（比 Evoformer 推理还久），因为要扫整个蛋白质数据库。优化它比优化模型本身收益更大——这也是为什么有专门的 `run_multiprocess_pre.py` 把预处理并行化。

---

## 三、Haiku/JAX → PyTorch 翻译

### 为什么要翻译

DeepMind 官方 AlphaFold2 用的是 **Haiku + JAX**（Haiku 是 DeepMind 自己的 JAX 神经网络库，JAX 是函数式自动微分框架）。但 JAX 生态在 HPC CPU 集群上的部署不如 PyTorch 顺：

- JAX 依赖 XLA 编译器，CPU 后端的向量化优化不如 PyTorch + 手写 C++ 扩展灵活；
- JAX 的部署、多进程、和原生 MPI 集成不如 PyTorch + mpi4py 成熟。

所以这个仓库做了一个**忠实翻译**（README 原话：a bona fide translation from Haiku/JAX to PyTorch），把官方模型用 PyTorch 重写，但**兼容 DeepMind 发布的官方权重**——这样既能用上 PyTorch 生态的优化（包括 kpex 的鲲鹏算子），又不用重新训练。

### 翻译的关键风险：数值一致性

JAX 和 PyTorch 的算子在边界情况下行为可能不同：浮点累加顺序、reduce 的精度、softmax 的数值稳定实现。翻译过来后，**第一件事就是和官方 JAX 版本做数值对齐**——同样的输入，输出坐标的 RMSD 要在容差内。这个仓库强调 "compatible to weights released from DeepMind"，潜台词就是"权重能加载，且数值对得上"。

---

## 四、JIT 推理：`run_modelinfer_pytorch_jit.py`

`run_modelinfer_pytorch_jit.py` 用的是 **PyTorch JIT**（`torch.jit`）做推理。JIT 把 PyTorch 的 eager 模型编译成静态图，好处是：

- **去掉 Python 解释器开销**：eager 模式每次算子调用都过 Python，JIT 后是纯 C++ 调度；
- **算子融合**：JIT 能把一些小算子（如 `transpose + reshape + matmul`）融合，减少 kernel 启动和中间内存；
- **和 kpex 算子替换配合**：JIT 化后的图，kpex 的算子替换更稳定（不会因为 eager 的动态行为导致替换失效）。

> 注意：JIT 和 kpex 算子替换有先后关系。一般是先 `kpex_alphafold` 替换算子，再 `torch.jit` 化——反过来 JIT 后的图结构变了，替换可能找不到目标算子。这是部署脚本的细节顺序。

---

## 五、AMBER 弛豫

### 为什么推理完还要弛豫

AlphaFold2 模型输出的原子坐标，有时会有**物理上不合理的地方**：键长键角偏离平衡值、原子重叠。AMBER（一套分子动力学软件）做**能量最小化（弛豫）**：把结构放进 AMBER 力场里，沿能量梯度松弛，消除这些物理冲突，得到更真实的结构。

### 本仓库的文件

- `run_amber.py`：AMBER 弛豫的 Python 入口；
- `one_amber.sh`：单条结构的弛豫脚本（"one" 暗示这是单样本，配合多进程批量调）。

工程上 AMBER 弛豫是个**独立的外部工具调用**——它不是 PyTorch 模型，是分子动力学程序。所以流水线里它是推理之后的**独立阶段**，和多进程/流水线并行（见[上一篇](/2026/12/10/16-AlphaFold2多进程推理与核绑定/)）配合：一个结构推理完，立刻丢给 AMBER 弛豫，同时下一个结构在推理。

> 性能特征：AMBER 弛豫也是 CPU 密集的，但它和推理的算力特征不同（MD 是力计算，不是矩阵乘），两者并行能更好地错峰用核。

---

## 六、PDB 评估：`run_pdb_eval.py`

弛豫后的结构要**评估质量**。`run_pdb_eval.py` 把预测结构和参考 PDB（如果有的话）做比对，算指标：

- **pLDDT**：AlphaFold2 自带的置信度（per-residue），高 pLDDT 表示该残基预测可信；
- **RMSD / TM-score**：和实验结构的整体相似度。

这一步主要是 IO + 轻计算，不是性能瓶颈，但是流水线闭环的最后一环——没有它，你不知道预测结果准不准。

---

## 七、指令集映射：Intel ↔ 鲲鹏

这个仓库原始版本的关键词是 `SPR AVX512 FP32` 和 `AMX-BF16`（Intel Sapphire Rapids）。搬到鲲鹏上要做指令集映射：

| Intel | 鲲鹏 (ARM) | 说明 |
| --- | --- | --- |
| **AVX512 FP32** | **ARM SVE / NEON FP32** | 512-bit 宽向量（Intel）vs SVE 可变长向量（鲲鹏）。浮点矩阵乘的向量化宽度不同，性能调优参数要重配 |
| **AMX-BF16** | **BF16 向量扩展 / KML BF16 算子** | AMX 是 Intel 专门的矩阵加速_tile 指令；鲲鹏没有等价硬件单元，靠 KML/KuTACC 的 BF16 软件优化算子补 |

关键区别：**Intel AMX 是硬件 tile 矩阵单元**，鲲鹏没有等价物。所以 BF16 矩阵乘在鲲鹏上要么走 SVE BF16 向量扩展（如果硬件支持），要么走 KML 的优化实现——这正是 kpex / KuTACC 要做的事（见[全景篇](/2026/12/10/13-鲲鹏HPC软件栈全景/)和[KuTACC 篇](/2026/12/10/14-KuTACC源码剖析与ABI设计/)）。

> 这也是为什么"换平台"不是改个 flag：AVX512→SVE 不是 1:1 映射，AMX→软件算子更是质变。性能要重新调基线、重新配 rankfile、重新选算子。

---

## 八、小结：一条链路的工程全景

把整条 AlphaFold2 CPU 推理链路串起来：

1. **PSI-BLAST 检索**（`run_psi_af2.py`）——耗时占比最大，多进程并行化；
2. **预处理/特征提取**（`run_multiprocess_pre.py`）——和检索、推理流水线并行；
3. **PyTorch JIT 推理**（`run_modelinfer_pytorch_jit.py` + `run_multiprocess_infer.py`）——算子已用 kpex 换成鲲鹏版，rankfile 钉核；
4. **AMBER 弛豫**（`run_amber.py` / `one_amber.sh`）——独立 MD 阶段，和推理错峰；
5. **PDB 评估**（`run_pdb_eval.py`）——闭环质量验证。

每一环都不是孤立优化，而是**整条链路协同**：预处理慢了拖推理，推理慢了拖弛豫，弛豫慢了堆积待评估结构。HPC 优化的本质就是找到这条链路上的瓶颈，打通它，然后找下一个。

> 回到系列起点：[鲲鹏 HPC 软件栈全景](/2026/12/10/13-鲲鹏HPC软件栈全景/)
> 上一篇：[AlphaFold2 多进程推理优化：MPI + 核绑定 + 数据并行](/2026/12/10/16-AlphaFold2多进程推理与核绑定/)

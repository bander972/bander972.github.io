---
title: AlphaFold2 多进程推理优化：MPI + 核绑定 + 数据并行
date: 2026-12-10 10:53:00
author: 矢量薄荷
categories:
  - 高性能计算
  - 生物计算
  - 性能优化
tags:
  - AlphaFold2
  - MPI
  - 核绑定
  - NUMA
  - 数据并行
  - 生物计算
  - 鲲鹏
description: AlphaFold2 CPU 多进程推理优化：MPI 通信、rankfile 核绑定、数据流水线并行、核隔离场景调优、MPI 接口适配。
cover: /covers/cover12.webp
---

> 仓库：[gitee.com/XeonYZhang/alphafold](https://gitee.com/XeonYZhang/alphafold)
> 系列导航：[鲲鹏 HPC 软件栈全景](/2026/12/10/13-鲲鹏HPC软件栈全景/)
> 上一篇：[kpex：在鲲鹏上扩展 PyTorch 的算子替换实践](/2026/12/10/15-kpex-PyTorch算子替换实践/)
>
> 本文讲应用层：算子已经用 kpex 换成鲲鹏优化版了，但单进程还是吃不满多核——怎么把 AlphaFold2 推理拆成多进程、用 rankfile 把进程钉到核上、让数据流水线并行起来。

---

## 一、起点：一个 CPU 推理的 AlphaFold2

这个仓库的起点是 **DeepMind AlphaFold2 的一个开源 CPU 推理实现**。原始版本干了两件大事：

1. 把官方的 **Haiku/JAX** 实现翻译成了 **PyTorch**；
2. 主打 **Intel Xeon CPU** 加速，关键词：`SPR AVX512 FP32` 和 `AMX-BF16`（Sapphire Rapids 的 AVX512 FP32 和 AMX BF16）。

它的设计取向很明确：**以 CPU 为主计算资源做加速**，可能在 GPU 上并不是最优（README 原话：may not provide an optimal speed on GPU）。

本仓库在这个基础上做**鲲鹏适配**：把算子换成 kpex 的鲲鹏版，把单进程推理改成多进程并行。提交记录里和鲲鹏适配直接相关的文件是这一批：

| 文件 | 作用 |
| --- | --- |
| `rankfile32core` / `rankfile64core` | MPI rankfile，把进程钉到核上 |
| `datapipeline_parallel.py` | 数据流水线并行 |
| `run_multiprocess_infer.py` | 多进程推理 |
| `run_multiprocess_pre.py` | 多进程预处理 |
| `run_psi_af2.py` | PSI-BLAST 运行，含 MPI 接口适配 |
| `psi_run_af2.sh` | **核隔离场景**调优脚本 |

---

## 二、为什么要多进程：CPU 推理的并行模型

GPU 推理的并行是"一个大模型在一块卡上算"，天然单进程吃满算力。CPU 推理不一样：一块 CPU 有几十上百个核，**单进程的 Python + PyTorch 很难吃满**——GIL、线程调度开销、NUMA 跨节点访存都会拖后腿。

所以 CPU 上做 HPC 推理的主流思路是**多进程 + 数据并行**：

- 把输入数据（要预测的蛋白质序列）切成多份；
- 起多个进程，每个进程跑一份；
- 进程间不共享状态（无锁），靠 MPI 做必要的通信。

AlphaFold2 推理的输入是独立的蛋白质序列，**样本之间无依赖**，天然适合数据并行。这就是 `run_multiprocess_infer.py` / `run_multiprocess_pre.py` 存在的原因。

---

## 三、rankfile：把进程钉到核上

### 为什么不能"起 64 个进程让 OS 自己调度"

鲲鹏是 NUMA 架构：多节点（socket），每节点多核，跨节点访存比节点内慢得多。如果 OS 调度器把一个进程在核之间来回迁移，会导致：

- **L1/L2 cache 反复失效**——刚热起来的数据被迁走，新核 cache 冷启动；
- **NUMA 跨节点访存**——进程迁到另一个 socket，它访问的内存在原 socket，延迟暴涨。

### rankfile 干什么

`rankfile32core` / `rankfile64core` 是 **MPI rankfile**：它显式声明"第 N 个 rank 绑定到哪些核"。MPI 启动时按 rankfile 把每个进程**钉（pin）到固定的核集合**，OS 不再迁移它。

- `rankfile32core`：32 核的绑定方案；
- `rankfile64core`：64 核的绑定方案。

不同核数的鲲鹏节点用不同 rankfile，这是"针对具体硬件拓扑调优"的体现——不是写一份通用配置，而是**按节点核数准备多份**。

### 绑定策略的权衡

rankfile 里的绑定粒度是核心调优旋钮：

| 策略 | 效果 | 代价 |
| --- | --- | --- |
| **每个 rank 绑 1 核** | 进程数 = 核数，并行度最大 | 单进程内存带宽受限，NUMA 压力大 |
| **每个 rank 绑多核（如 4 核）** | 单进程吃满一个 NUMA 节点的带宽 | 进程数少，调度开销低但并行度降 |
| **跨 socket 绑** | 通常要避免 | 跨节点访存拖慢 |

实际选哪种取决于 AlphaFold2 各阶段（MSA、Evoformer、结构模块）是算力密集还是带宽密集。这就是为什么需要 `psi_run_af2.sh` 这种**针对具体场景的调优脚本**。

---

## 四、核隔离场景调优

提交记录：`psi_run_af2.sh` → **增加AF2核隔离场景下调优代码**。

### 什么是核隔离

"核隔离"通常指在 OS 层面把某些核**从普通调度池里摘出去**（比如 Linux 的 `isolcpus`，或 cgroup `cpuset`），只让指定的进程跑在那些核上。好处是**消除了其他进程（系统服务、别的任务）的干扰**，让性能测试/推理的时间可重复。

### 为什么 AlphaFold2 要单独搞一份

核隔离场景下，rankfile 的绑定策略可能要变——因为可用的核集合变了。`psi_run_af2.sh` 就是针对"核隔离后的核拓扑"单独写的调优脚本：它假设某些核已经被隔离出来专给 AF2 用，于是 rankfile 和进程数都按隔离后的可用核来配。

> 排错经验：在同一台机器上，"普通跑"和"核隔离跑"的性能可能差很多，且差值不来自代码差异，来自**干扰**。做性能基线时一定要声明是不是核隔离场景，否则数字不可比。

---

## 五、数据流水线并行

### 单进程时数据是串行的

AlphaFold2 推理不只是"前向一次"。完整流水线是：

1. **预处理**：序列输入 → MSA 检索（PSI-BLAST / Jackhmmer）→ 特征提取；
2. **推理**：特征 → Evoformer → 结构模块 → 原子坐标；
3. **后处理**：AMBER 弛豫（松弛结构）→ 评估（pLDDT 等）。

单进程时这三个阶段串行：预处理完才推理，推理完才弛豫，整条链上**总有一个阶段在忙、另外两个在等**。

### `datapipeline_parallel.py` 干什么

把数据流水线**并行化**：当进程 A 在推理第 N 条序列时，进程 B 在预处理第 N+1 条，进程 C 在弛豫第 N-1 条。三个阶段重叠执行，吞吐量上来。

这和多进程数据并行（第三、四节）是两个层面的并行：

| 并行类型 | 维度 | 解决的问题 |
| --- | --- | --- |
| 多进程数据并行 | 样本间 | 多条序列同时算，吃满核数 |
| 流水线并行 | 阶段间 | 预处理/推理/后处理重叠，消除阶段空等 |

真实部署里两者叠加：多个进程各自跑一条流水线，每条流水线内部阶段又重叠。

---

## 六、MPI 接口适配：一个容易被忽略的改动

提交记录里有一条很关键但不起眼的改动：

> `run_psi_af2.py`：**set mpi interface from `kpex._C.mpi.initialize` to `kpex._C.mpi.comm_i...`**

这是把 MPI 初始化调用从 `kpex._C.mpi.initialize` 改成 `kpex._C.mpi.comm_init`（`comm_i...` 是 `comm_init` 的截断）。

### 为什么这个改动重要

`kpex._C` 是 kpex 的 C++ 扩展模块（`csrc/` 编译出来的）。这个改动说明：

1. AlphaFold2 多进程是**通过 kpex 暴露的 MPI 接口**来初始化通信的，不是直接调系统 `mpi4py`——kpex 把 MPI 初始化也封装进去了；
2. kpex 那侧把接口从 `initialize` 重构成了 `comm_init`（更明确：初始化的是 communicator），AlphaFold2 这边要跟着改。

> 这是"中间层重构接口、上层跟着适配"的典型案例。能发现并改对这个，说明对 kpex 和 AF2 两层的接口契约都熟——这也是为什么把它列入"本人有修改记录、可复核"的提交。

---

## 七、小结

AlphaFold2 应用层的优化，核心是**把 CPU 的并行能力吃满**：

1. **多进程数据并行**（`run_multiprocess_infer/pre.py`）：样本间无依赖，多进程各跑一条；
2. **rankfile 核绑定**（`rankfile32/64core`）：把进程钉到核，消除迁移和 NUMA 跨节点；
3. **核隔离调优**（`psi_run_af2.sh`）：隔离核消除干扰，性能数字可重复；
4. **流水线并行**（`datapipeline_parallel.py`）：预处理/推理/后处理阶段重叠；
5. **MPI 接口适配**（`run_psi_af2.py`）：跟着 kpex 的接口重构改初始化调用。

下一篇把视角拉到**整条推理流水线**：从 PSI-BLAST 检索、JAX→PyTorch 翻译，到 AMBER 弛豫和 PDB 评估。

> 下一篇：[AlphaFold2 CPU 推理全链路：从 PSI-BLAST 到 AMBER 弛豫](/2026/12/10/17-AlphaFold2-CPU推理全链路/)
> 回到：[鲲鹏 HPC 软件栈全景](/2026/12/10/13-鲲鹏HPC软件栈全景/)

---
title: 10 · ARM SIMD（NEON/SVE/SME）与 GEMM 优化
date: 2026-12-08 15:20:01
author: 矢量薄荷
categories:
  - 性能优化
  - ARM SIMD
tags:
  - ARM
  - NEON
  - GEMM
description: 10 · ARM SIMD（NEON/SVE/SME）与 GEMM 优化
---

> **来源**：云端 Kimi chat 会话（2024-08 ~ 2025-11）。
> **证据等级**：AI 问答记录，指令语义以 ARM 官方文档（ACLE / Intrinsics 指南）为准。
> **覆盖会话**：2024-08-06 SME水线、2024-08-16 SME、2024-12-23 SIMD Unrolling矩阵打包、2025-01-02 NEON intrinsics/分块GEMM调试、2025-01-14 MLAS系列、ACL库调用流程、PyTorch 3D卷积（ACL架构）、ARM增强汇编器、SVE Intrinsics、2025-10-17 SLEEF/exp_u20、2025-10-20 SLEEF SVE atanh、SVE vs NEON浮点性能、2025-11（SVE2 vs SVE）。

---

## 1. NEON Intrinsics

- 命名规则（以 `vld1q_f32` 为例）：`v`=NEON 向量指令；`ld1`=load 单数据集；`q`=128 位 Q 寄存器；`_f32`=数据类型 32 位 float。即一次连续读 4 个 float 进 128 位寄存器。
- `vfmaq_laneq_f32`：`vf`=浮点；`maq`=乘加（fused multiply-add）；`lane`=从另一向量取单个 lane 广播参与运算；`q`/`f32` 同上。等价于 `a + b * c[lane]`，是 GEMM 内层 kernel 的核心指令（一个 lane 广播乘整行累加）。
- `arm64` 与 `aarch64`：同一架构（ARMv8 64 位）的两种叫法；AArch64 是 ISA 正式名，编译器选项用 `-march=armv8-a`。

## 2. SVE / SVE2

- SVE：可伸缩向量扩展，向量长度 **128 ~ 2048 bit 可变**（同一二进制适配不同硬件宽度），引入谓词寄存器做按位掩码，是 NEON 之后 ARMv8.2+/ARMv9 的 SIMD 路线。
- SVE intrinsics 在 `arm_sve.h`（ACLE），分类含 load/store、算术、谓词操作等；SVE 汇编矩阵乘示例同样按分块 + 外积累加思路组织。
- 性能对比（与 NEON 同平台）：
  - **短向量场景 NEON 更快**（固定 128 位，控制逻辑简单、加载开销小）。
  - **长向量/数据密集场景 SVE 占优**：一次处理更多数据，减少循环与指令开销；实测 SVE 512bit 对比 NEON 128bit 在矩阵乘类 kernel 上可达数倍提升（Mac M4 Pro 上 SVE2 动态量化 GEMM kernel 单线程最高 +200%）。
  - **SVE2 vs SVE**：同宽度浮点峰值基本持平；SVE2 的提升在整数/复数乘加、DSP/多媒体、密码学指令（组合操作省临时寄存器与循环），部分内核场景快 13%~62%。
- SLEEF（SIMD Library for Evaluating Elementary Functions）提供 SVE 后端的初等函数：`atanh` 对应 `Sleef_atanhdx_u10rvvm2`（double）/`Sleef_atanhfx_u10rvvm2`（float），输入域 (-1,1)；`exp` 类可按类似 API 组织（`exp_u20` 这类内部命名通常指精度等级/向量宽度的变体）。

## 3. SME（Scalable Matrix Extension）

- ARMv9 的矩阵扩展，建立在 SVE2 之上，新增二维矩阵块（tile）寄存器状态。
- 能力：矩阵 tile 的存储/存取/插入/提取（含 on-the-fly 转置）、SVE 向量**外积**（outer product）累加、Streaming SVE 模式（tile 宽度与向量等宽，吞吐更高）。
- 代表指令：`svld1_hor_za32`（从内存水平加载到 ZA tile 的列向量）、`svst1_ver_za32`（把 ZA tile 的列向量垂直存回内存）——加载/存储方向（hor/ver）与寄存器组（za32）是命名关键。
- 外积引擎意义：一次读操作产出多个结果，提高乘/读比，适合 GEMM 类负载；对 AI/ML（AR/VR、图像处理）矩阵密集场景收益大。

## 4. 分块 GEMM 优化实战（2024-12 ~ 2025-01 的调试全过程）

### 4.1 原理
- 分块（blocking/tiling）把大矩阵切成小块，提高缓存局部性；配合循环展开（unroll，如 "unroll 8*4"：每次处理 8 元素、重复 4 次）减少循环开销、利于指令调度。
- `pack_right_B`：把 B 的列打包转置成行连续存放（packed_B），让内层循环连续访存；`SIMD_UNROLLD4` 这类宏控制展开因子。
- GEMM 公式：`C = α·(A·B) + β·D`，α/β 为标量，D 为可选累加矩阵；分块只是实现手段，数学等价。
- Fox 乘法 vs Cannon 算法：Fox 通信轮次少，适合共享内存/低延迟互联；Cannon 每步块旋转，适合分布式内存。

### 4.2 踩过的坑（高价值排错记录）
1. **结果矩阵 C 只填充了部分值（32/16 或 8/16）**：
   - 初始化函数写成了转置函数，矩阵没被正确初始化；
   - `matrix_multiply` 里 `mm`/`nn` 索引计算错误 + 循环增量不对，只算了部分块；
   - `blocking_matrix` 分块边界没处理最后一块（K 为奇数时丢尾块）。
2. **`malloc(): corrupted top size` / `corrupted size vs. prev_size` / `double free`**：
   - 主因是 packedA/packedB 索引越界写、重复 free；
   - packedA/B 的分配大小应按**分块大小**（blockLength×blockWidth）而非整个矩阵分配，否则会越界或分配失败。
3. **`'b' undeclared`**：宏 `#define B(i,j) b[(j)*LDB+(i)]` 引用了未声明的外部变量，使用处先声明。
4. **行主序 ↔ 列主序切换**：宏 `#define A(i,j) a[(j)*LDA+(i)]`（列主序）改 `a[(i)*LDA+(j)]`（行主序）时，初始化、打印、打包、乘法函数里的索引**要同步改**，只改宏会全错。
5. `uint32_t` 索引溢出：大矩阵时索引/分配大小计算注意 32 位上限。
6. GDB 配合：`-g` 编译、`file` 加载符号、`start` 起步、SIGSEGV 后 `bt` 定位越界点（详见文档 08）。

## 5. MLAS（Microsoft Linear Algebra Subroutines）

- 定位：ONNX Runtime CPU EP 默认的线性代数后端，提供 GEMM/卷积/池化/激活/量化等 kernel；`extern "C"` 声明各平台 kernel 函数指针，按宏（`MLAS_TARGET_AMD64_IX86`、FORCE_GENERIC_ALGORITHMS 等）条件编译选实现（SSE/AVX/...）。
- QGEMM 输出处理器：`MLAS_QGEMM_OUTPUT_PROCESSOR` 抽象基类（纯虚 `Process(int32_t*, startRow, startCol, countPerRow, ...)`）；`MLAS_QGEMM_SCALE_BIAS_OUTPUT_PROCESSOR` 继承之，额外应用 scale/bias，构造参数含 Output 指针、LeadingDimensionOutput、Scale、Bias、Mode（ZeroMode 等）。
- 类设计技巧：`explicit` 防隐式转换；`MLAS_NO_EXCEPTION` 宏下用 iostream/android log 替代异常。
- ARM ComputeLibrary 的 `GemmTuner.py` 示例：`NativeGEMMConfig(NamedTuple)`（m0/n0/k0 分块参数），`@classmethod parse_from_strs` 从字符串解析配置——GEMM 调优就是把 (m0,n0,k0) 作为搜索空间。

## 6. ACL（ARM ComputeLibrary）与 ONNX EP

- ACL 调用流程：配置 → 校验 → prepare → run（`execute_window_loop` 之类按窗口分片执行）；架构上算子类 + 虚函数多态（configure/run 等接口），x86→ARM 迁移主要是替换底层 kernel。
- ONNX Runtime 各 EP：CPU EP 默认用 MLAS；ACL EP 用 ARM ComputeLibrary 后端（ARM 上 conv/gemm 等）。
- PyTorch aten 的卷积在 CPU 上另有 oneDNN/MKLDNN 路径（见文档 09），与 ACL 是不同后端。

## 7. 汇编器与编译

- ARM 平台汇编器：GAS（GNU as，`.s` 文件、AT&T/ARM 语法）与 NASM（x86 为主）风格不同；ARM 上 intrinsics 优先于手写汇编（可维护性好，编译器负责调度）。
- 编译 ARM 目标：`-mcpu=<型号>` 指定处理器（生成针对该核优化代码）、`-march=armv8-a` 指定 ISA；SVE 编译需要支持 SVE 的 `-march`（如 armv8.2-a+sve 或具体核型）。
- PyTorch 编译 SVE512 相关：在 aten 算子里加打印调试（iostream）、`Caffe2_perfkernels_sve` 依赖 `Caffe2_PROTO` 的 CMake 配置问题（Protobuf，见文档 08）。
- SVE 长度在 HPC 的收益：向量越长单次处理数据越多、循环与分支越少；配合谓词寄存器处理尾部（tail predication），比 NEON 的标量尾循环高效。

## 8. 交叉引用

- GEMM/算子性能方法论与 RDMA 性能优化文档（根目录 `04-高性能RPC性能优化方法论.md`）的"先定位瓶颈再优化"思路一致。
- aten 卷积/linear 调用链、oneDNN 对比见本文档库 `09-PyTorch源码与算子.md`。
- 编译排错（CMake/GCC/GLIBC/gtest）见 `08-构建工具链与编译排错.md`。

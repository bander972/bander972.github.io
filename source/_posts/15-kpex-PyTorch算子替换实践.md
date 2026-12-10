---
title: kpex：在鲲鹏上扩展 PyTorch 的算子替换实践
date: 2026-12-10 10:52:00
author: 矢量薄荷
categories:
  - 高性能计算
  - 鲲鹏软件栈
  - AI 框架
tags:
  - PyTorch
  - kpex
  - 算子替换
  - KML
  - KUPL
  - 鲲鹏
description: kunpeng-extension-for-pytorch (kpex) 实践：扩展官方 PyTorch、KML/kudnn 依赖、算子替换 API kpex_alphafold、libc++ 编译冲突处理。
cover: /covers/cover11.webp
---

> 仓库：[gitee.com/XeonYZhang/kunpeng-extension-for-pytorch](https://gitee.com/XeonYZhang/kunpeng-extension-for-pytorch)
> 系列导航：[鲲鹏 HPC 软件栈全景](/2026/12/10/13-鲲鹏HPC软件栈全景/)
> 上一篇：[KuTACC 源码剖析：构建、ABI 与动态库设计](/2026/12/10/14-KuTACC源码剖析与ABI设计/)
>
> 本文讲中间层 kpex：它怎么挂在官方 PyTorch 旁边、怎么用一个 Python API 把模型算子换成鲲鹏优化版、安装时为什么要写一串奇怪的 CFLAGS。

---

## 一、kpex 是什么

全称 **kunpeng-extension-for-pytorch**，缩写 **kpex**。README 的定位原话：a package for extending the official Pytorch that can easily obtain performance on Kunpeng platform。

关键词是 **extending the official Pytorch**——它**不重写 PyTorch**，而是在官方 PyTorch 旁边挂一个扩展包。这样做的代价是上游 PyTorch 升级时 kpex 要跟，但好处是应用层（比如 AlphaFold2）的代码几乎不用动——模型还是那个 `nn.Module`，只是推理前调一下替换 API。

kpex 依赖两个鲲鹏部件：

| 部件 | 角色 |
| --- | --- |
| **KML**（Kunpeng Math Library） | 鲲鹏数学库，提供 BLAS / 向量算子 |
| **KuTACC** | Transformer 专用算子加速库（见[上一篇](/2026/12/10/14-KuTACC源码剖析与ABI设计/)） |

所以 kpex 是"把 KuTACC 的算子能力暴露给 Python / PyTorch 模型"的那层胶水。仓库目录也印证了这一点：

```
kunpeng-extension-for-pytorch/
├── csrc/          # C++ 源码（PyTorch 扩展的 C++ 侧）
├── kpex/          # Python 包（对外 API）
├── kpex_example/  # 优化接口使用用例（本人提交：增加优化接口使用用例）
├── thirdparty/    # 第三方补丁
└── setup.py
```

---

## 二、安装：那一串 CFLAGS 在干什么

### 环境准备

```bash
# 1. 鲲鹏平台编译安装 pytorch（按"pytorch 使能 KML 操作指南"）
# 2. 加载 kutacc 环境
module use /xxx/xxx/xxx/xxx/xxx/modulefiles
module load xxx/xxx/kutacc
# 3. 装构建依赖
pip install ninja==1.11.1.1 pybind11==2.11.1
```

### 安装命令

```bash
CFLAGS="-stdlib=libc++ -lc++abi" KPEX_BUILD_TYPE=release KUTACC_ROOT=/xxx/xxx/kutacc \
  pip install --editable .
```

这条命令里塞了三个东西，每个都有原因：

| 参数 | 解决的问题 |
| --- | --- |
| `CFLAGS="-stdlib=libc++ -lc++abi"` | **C++ 标准库对齐**：强制 kpex 的 C++ 扩展用 libc++（LLVM）而非默认的 libstdc++。这是因为 KuTACC / KML 那侧用的是 libc++（毕昇编译器默认链 libc++），kpex 必须对齐，否则跨库传 `std::string`/`std::vector` 会 ABI 不一致。详见 [KuTACC 那篇的 stdc++ 讨论](/2026/12/10/14-KuTACC源码剖析与ABI设计/#五关键工程问题用-stdc-还是-libc-构建)——那是另一条解法（让 KuTACC 改用 stdc++），这里是反过来让 kpex 对齐 libc++。**两条路都行，关键是一条栈里所有人用同一个 stdlib。** |
| `KPEX_BUILD_TYPE=release` | 构建类型，传给 C++ 编译的优化级别 |
| `KUTACC_ROOT=/xxx/kutacc` | 告诉 kpex KuTACC 装在哪，构建时据此找头文件和库 |
| `--editable` | **开发态**安装：源码改动不用重装，import 立即生效。这是 kpex 开发期调试算子替换的关键 |

### `--editable` 的意义

`pip install --editable .` 装的是"指向源码的软链接"，不是拷贝。改了 `kpex/` 下的 Python 代码，`import kpex` 直接看到新版本；改了 `csrc/` 下的 C++ 代码，重新 `python setup.py build_ext --inplace` 即可，不用 `pip install` 重来。这是做"算子替换效果对比"实验时省时间的核心手段。

---

## 三、核心思路：算子替换（operator replacement）

kpex 不改你的模型代码，而是在**模型加载后、推理前**做一次"手术"：把模型里某些算子的前向实现，替换成调 KuTACC / KML 的版本。

### 代表接口：kpex_alphafold

```python
import kpex

# model：原始 alphafold2 模型（nn.Module）
# model_config：alphafold2 的 config
new_model = kpex.tpp.alphafold.alphafold.kpex_alphafold(model, model_config)

# 之后 new_model 正常 forward，但内部部分算子已是鲲鹏优化版
```

| 参数 | 类型 | 描述 | 方向 |
| --- | --- | --- | --- |
| `model` | 模型类 | alphafold2 模型 | 输入 |
| `model_config` | 配置类 | alphafold2 的 config | 输入 |
| `new_model` | 模型类 | 优化后的 alphafold2 模型 | 输出 |

注意它**返回一个新模型对象**，不改原 model——这是好习惯，方便对比"替换前 vs 替换后"的精度和性能，出问题能立刻回退到原模型。

### 为什么是"替换"而不是"新写一个"

因为 AlphaFold2 的模型结构是固定的（Evoformer + 结构模块），通用 PyTorch 算子跑得起来但慢。直接重写整个模型风险极高（精度对齐地狱）。**只替换性能瓶颈算子**（attention、softmax 之类），既拿到鲲鹏向量化收益，又把改动面压到最小、精度风险可控。这是这套栈在工程上能落地的核心权衡。

---

## 四、维护期的工程问题

kpex 不是写完就完，提交记录里有几条典型的"维护期"工作，都是真实踩坑：

### 1. kudnn 更名

提交：`kudnn更名`（setup.py）。**kudnn** = **K**unpeng **DNN**（深度神经网络算子库），是 KML 体系下的 DNN 组件。组件改名后，kpex 里所有引用旧名的地方都要同步改，否则 `import kpex` 直接 `ModuleNotFoundError`。这类改名在底层库演进里很常见，kpex 作为上层要跟着做"全局 rename + 回归测试"。

### 2. Bisheng 5.0 编译报错修复

提交：`add pytorch-v2.5.0-thirdparty-libnop.patch for bisheng 5.0 compile error fixing`（thirdparty/）。

毕昇编译器从旧版升到 5.0 后，编译第三方 `libnop` 报错——这是**工具链升级撞上第三方依赖**的典型场景。解法是给第三方补一个 patch，专门适配毕昇 5.0。

> 教训：底层编译器/工具链升级，是 HPC 软件栈**最频繁的破坏性变更来源**。每次毕昇 / HPCKit 升版本，都要跑一遍全栈编译 + 冒烟测试，光靠 CI 不一定够（CI 跑的可能是旧工具链）。

### 3. 代码规范 + 用例补全

提交：`代码规范+1`（csrc/、kpex/）、`增加优化接口使用用例`（kpex_example/）。

`kpex_example/` 里放的是优化接口的**使用用例**——这是接口能被上层（AlphaFold2）正确使用的前提：没有用例，上层适配时只能猜 API 怎么调。本人补用例这条提交，直接降低了 AlphaFold2 适配 kpex 的成本（[下一篇](/2026/12/10/16-AlphaFold2多进程推理与核绑定/)会看到 AlphaFold2 就是照着这个接口适配的）。

---

## 五、小结

kpex 这一层的工程价值，是**用最小改动面把鲲鹏算子能力接入 PyTorch 生态**：

1. 以扩展包形式挂在官方 PyTorch 旁边，不重写框架；
2. 用 `pip install --editable` 做开发态，算子替换实验快速迭代；
3. 用 `kpex_alphafold` 这类"返回新模型"的替换 API，把改动面压在算子级、精度可控；
4. 用 `CFLAGS=-stdlib=libc++` 对齐底层 KuTACC 的 C++ 标准库；
5. 跟着底层（kudnn 改名、毕昇升级）做维护期适配，保证栈不断。

底层（KuTACC）管二进制兼容，中间层（kpex）管框架接入，到了应用层就只需要关心"怎么把 AlphaFold2 跑得多进程、跑得满核"——这是下一篇的主题。

> 下一篇：[AlphaFold2 多进程推理优化：MPI + 核绑定 + 数据并行](/2026/12/10/16-AlphaFold2多进程推理与核绑定/)
> 回到：[鲲鹏 HPC 软件栈全景](/2026/12/10/13-鲲鹏HPC软件栈全景/)

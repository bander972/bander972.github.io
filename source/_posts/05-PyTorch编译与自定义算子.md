---
title: PyTorch 编译栈与自定义算子
date: 2026-12-04 10:12:33
author: 矢量薄荷
categories:
  - AI 框架
  - PyTorch
tags:
  - PyTorch
  - 自定义算子
  - 编译
description: PyTorch 编译栈与自定义算子
---

> 来源：2025-12 ~ 2026-03 关于 `torch.compile` 源码、自定义后端、KDNN 算子适配、`pybind11` 绑定的多轮讨论。
> 定位：把「框架怎么把 Python 模型变成可执行图」和「怎么把自研算子挂进这条链路」讲清楚，作为算子开发的底层地图。

## 一、`torch.compile` 的真实调用链（PyTorch 2.5.0）

```
torch.compile(model, backend=...)
  └─ compile_fx                 顶层：读配置、选后端、组装 compiler
      └─ compile_fx_inner       上下文：禁 dispatch、LazyGraphModule、fresh cache、DebugContext、计时
          └─ _compile_fx_inner  调度：缓存命中判断、参数检查、CUDA Graph 可行性判定
              └─ fx_codegen_and_compile
                  ├─ view_to_reshape
                  ├─ FakeTensorProp            形状/元信息传播，不占真实显存
                  ├─ post_grad_passes          图级优化
                  ├─ split_const_gm            AOT 模式下的常量折叠
                  ├─ GraphLowering.run         下降到 Inductor IR
                  ├─ compile_to_fn             codegen（Triton / C++）
                  └─ CompiledFxGraph           产物：可调用对象 + 缓存元数据
```

**一个必须纠正的旧认知**：2.5.0 里没有 `_wrap_compiled_function` / `_cache_compiled_result`。封装与缓存已经收进 `CompiledFxGraph` 与 `codecache`。看到这两个函数名的“源码解析”基本是凭印象编的。

### 三条硬约束

1. **被编译的 FX 图必须返回 tuple/list**，否则 `assert` 失败。`graph_returns_tuple` / `make_graph_return_tuple` 负责补齐。
2. **FakeTensor 阶段不允许真实分配显存**，动态形状靠 `ShapeEnv` 传播 `SymInt`；一旦有算子实现绕开 fake kernel，编译期就会炸。
3. **CUDA Graph 不是默认开关**，要同时满足：输入地址固定（`static_input_idxs`）、GPU 指针按 128B 对齐、图内无内存重叠。`complex_memory_overlap` 会对 `stride=0` 的 expanded 维度做特判，避免假阳性。

### 三种编译形态

| 形态 | 入口 | 特点 |
| --- | --- | --- |
| 训练 | fw / bw 两个 compiler | 反向图用 `min_cut_rematerialization_partition` 做分区与重算 |
| 推理 + freezing | `fw_compiler_freezing` | 常量折叠 + 权重转 channels_last，收益最直接 |
| AOT 预编译 | `split_const_gm` | 常量单独成图，减少重复计算 |

### 算子分解（decomposition）

`torch._inductor.decomposition` 是「高层算子 → 原子算子」的规则库，`select_decomp_table()` 按设备、模式、配置动态拼表，交给 AOTAutograd 先分解再编译。

典型链路：`F.linear` → `mm + add`（外加必要的 transpose/reshape）。**分解的意义是让融合成为可能**——分解后 `mm+add` 才能被编成一个 Triton kernel。自定义算子如果不想被分解，要么注册进 decomposition 表，要么在 meta 函数里把语义写清楚，避免 Inductor 猜错。

### 调试开关

| 开关 | 作用 |
| --- | --- |
| `TORCH_COMPILE_DEBUG=1` | 落盘 `torch_compile_debug/`，含前后图、IR、codegen 产物 |
| `TORCH_LOGS=+inductor` | 实时打印 Inductor 决策 |
| `INDUCTOR_TRITON_AUTOTUNE=0` | 关闭 autotune，编译快、性能略降 |
| `INDUCTOR_DEBUG=1` | 打开 ShapeEnv 动态形状追踪 |
| `TORCHDYNAMO_VERBOSE=1` | 打印 Dynamo 断图原因 |

## 二、Eager / FX / Dynamo / JIT 的边界

这是最容易混淆的一组概念，判断标准只有一条：**图结构是否随输入重建**。

| 机制 | 建图时机 | 动态控制流 | 备注 |
| --- | --- | --- | --- |
| Eager | 每次前向按 Python 顺序执行，不建持久图 | 天然支持 | Define-by-Run，图是临时概念 |
| `symbolic_trace` | 一次性静态分析，生成固定 FX Graph | **两个分支都会被编码进图**，运行时按数据选路 | 图结构固定，`id(gm.graph)` 恒定 |
| `torch.jit.trace` | 记录本次输入走过的路径 | **会丢控制流** | 只适合结构稳定的模型 |
| Dynamo | 运行时字节码分析 + 守卫 | 支持，遇不支持算子会 graph break | 编译栈的入口 |

结论：**“能捕获 if/for” 不等于 “生成动态图”**。FX 是静态图，只是它把控制流也变成了图里的分支节点。

## 三、FX Pass 的两种改法

替换一个算子，节点只有两种形态，必须分别处理：

| 节点形态 | 判定 | 改法 |
| --- | --- | --- |
| 模块级 | `node.op == "call_module"` | `delete_submodule` + `add_submodule` 换模块实例 |
| 函数级 | `node.op == "call_function" and node.target == F.linear` | 直接替换 `node.target` |

模块级替换有三条纪律：

1. **共享原 Parameter 对象，不做拷贝**，否则训练时梯度写不回原参数。
2. 如果新模块需要包装，把原 `weight` / `bias` 用 `copy_` 搬进去，并保持 `requires_grad`。
3. 改完必须 `gm.graph.lint()` + `gm.recompile()`，再 `eliminate_dead_code()` 清理孤立节点。

### 自定义后端注册

```python
torch._dynamo.register_backend(name="kudnn", compiler_fn=my_compiler)
torch.compile(model, backend="kudnn")
```

`compiler_fn(gm, example_inputs)` 的返回值只要是可调用对象即可。**不要**在这里再调一次 `torch.compile`，会递归。

### 自定义 `autograd.Function` 的底线

前向做了缩放/重排，反向必须**严格**按同一变换求导。实践里最可靠的验证方式是“标记法”：

```python
# 前向故意乘 0.1 作为生效标记
assert torch.allclose(compiled_out, eager_out * 0.1, atol=1e-5)
compiled_out.sum().backward()   # 再确认梯度能通、数值对得上
```

只测前向不测反向，是自定义算子最常见的漏检。

## 四、Linear + BN 融合（eval）的等价条件

数学上：

\[
y = \frac{\gamma (Wx+b-\mu)}{\sqrt{\sigma^2+\varepsilon}} + \beta
\]

等价于新的仿射：

\[
W' = \frac{\gamma}{\sqrt{\sigma^2+\varepsilon}} W,\qquad
b' = \frac{\gamma (b-\mu)}{\sqrt{\sigma^2+\varepsilon}} + \beta
\]

前置条件缺一不可：

- BN 必须是 `eval` 且 `track_running_stats=True`（用 running mean/var，不是 batch 统计）；
- Linear 的输出**只能被 BN 一个节点消费**（多消费者不能折叠）；
- 中间不能夹 ReLU 等非线性；
- `symbolic_trace` 不能遇到依赖数据的 Python 控制流。

## 五、`contiguous` 的真实语义

- `x.contiguous()` 对已连续张量**直接返回自身**（`x is y == True`），零拷贝零开销。
- 非连续才复制。所以热路径上的“防御性 `.contiguous()`”是安全的，但不能拿它当万能药——它可能悄悄复制一整块大张量。
- 破坏连续性的常见操作：`t()` / `transpose()` / `permute()` / `narrow()`；对非连续张量调 `view()` 会直接报错，应改 `reshape()`。
- 判断是否发生拷贝的实证手法：比 `id(x)`。

进入第三方库（KDNN / oneDNN / cuDNN）前先 `is_contiguous()` 判断并按需转换，是适配层的标准动作。

## 六、`pybind11` 绑定 PyTorch 算子的范式

目标：Python 侧签名与 `torch.nn.functional` 完全一致，调用方替换无感。

```cpp
// C++：可选参数用 std::optional
at::Tensor kudnn_linear(const at::Tensor& input,
                        const at::Tensor& weight,
                        const std::optional<at::Tensor>& bias_opt);

// 绑定：默认值用 py::none()
m.def("linear", &kudnn_linear,
      py::arg("input"), py::arg("weight"), py::arg("bias") = py::none());
```

配套细节：

- 取可选张量用 `at::borrow_from_optional_tensor(bias_opt)`，避免多余拷贝；
- 参数类型转换（int / tuple / list → `std::vector<int64_t>`）自己写，别指望 `SymIntArrayRef` 直接绑；
- 转换函数统一做**非负校验 + 长度校验**，错误信息带 `expected/got` 与索引位置；
- 返回值直接 `return vec;`，靠 RVO/NRVO，不要手动 `std::move` 制造混乱。

## 七、这一层的经验总结

1. **先对齐语义，再谈性能**。第三方库的参数约定（如 dilation 差一、padding 左右分开）不统一，语义错位时性能数据毫无意义。
2. **替换粒度选模块而不是函数**，能复用 `state_dict`、`eps`、`elementwise_affine` 等全部原生语义。
3. **缓存要带完整 key**。形状、stride、dtype、device、groups 少一个字段，就会在换模型时命中错误缓存。
4. **能编译不等于能跑**。FX 图 lint 通过、`recompile` 成功，只说明图合法；数值与梯度必须另测。
5. **不要伪造检测结果**。为了让 CMake 过而 `set(OpenMP_FOUND TRUE)`，会把“找不到依赖”变成“链接期神秘失败”，排查成本高一个量级。

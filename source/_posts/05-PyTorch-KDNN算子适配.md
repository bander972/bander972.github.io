---
title: PyTorch × KDNN 算子适配项目
date: 2026-12-04 10:14:18
author: 矢量薄荷
categories:
  - AI 框架
  - 算子适配
tags:
  - PyTorch
  - KDNN
  - 算子
description: PyTorch × KDNN 算子适配项目
---

> 时间跨度：2026-01 ~ 2026-03
> 关键词：Kunpeng、KDNN、kpex、自定义算子、算子替换、参数校验、wheel 打包
> 说明：原始代码不在本机，本文依据会话中的代码片段、报错与结论整理，用于复盘与复用。

## 一、项目背景与目标

在鲲鹏平台上，用华为 KDNN 加速库替换 PyTorch 原生算子，目标是：

1. **API 完全兼容**：下游模型改一行替换即可跑，不需要改调用代码；
2. **数值对齐**：前向结果在容差内一致，反向梯度能正常回传；
3. **可校验**：优化前后的模型参数、张量合法性可自动检查并生成报告；
4. **可交付**：能编成 wheel，在目标机装完即用。

## 二、分层架构

```
Python 层     kudnn.py        KudnnLayerNorm / kudnn_conv2d 等封装，签名对齐 torch.nn.functional
绑定层        bind.h          pybind11，py::arg 默认值与 F.* 一致
适配层        kudnn_adapter.h at::Tensor ↔ KDNN::TensorInfo、类型/布局映射、形状推导
计算层        KDNN API        ConvolutionLayerFWD / LayerNormLayerFWD，算法 AUTO 选择
参考层        layer_norm.cpp  纯 C++ 参考实现，用于对拍
```

分层的价值：**PyTorch 语义只在最上面一层解释一次**，越往下越是纯 C++ 与硬件库语义。这样换底层库（KDNN → oneDNN）时只改适配层。

## 三、实施要点

### 1. 模块替换要“继承 + 共享参数”

```python
class KudnnLayerNorm(nn.LayerNorm):
    def forward(self, x):
        return kpex.layer_norm(x, self.normalized_shape, self.weight, self.bias, self.eps)
```

- 继承 `nn.LayerNorm`，`state_dict`、`elementwise_affine`、`eps` 全部复用；
- pass 里替换模块时**共享原 `Parameter` 对象**（不 `copy`），训练时梯度才写得回原参数；
- 递归 `named_children()` 时用 `isinstance` 判断，避免误伤自定义子类。

### 2. 参数解析自己写，不赌 pybind 的自动转换

- `normalized_shape` 允许 int / list / tuple，C++ 用 `py::object` 接，再手写 `parse_normalized_shape`；
- 所有形状参数统一走 `python_to_int64vector(param, target_dim)`：预分配 `reserve`，逐项校验非负，长度不符直接抛出带 `expected/got` 的错误；
- `padding` 要额外支持字符串 `"valid"` / `"same"`：`"same"` 要求 stride 全 1，并按 `(kernel-1)*dilation/2` 反推 padding。

### 3. 语义对齐：dilation 差一是最大的坑

KDNN 的 dilation 参数语义是「膨胀减一」，PyTorch 是原值：

```cpp
std::vector<int64_t> dilation_vec_kdnn = getVec(dilation_vec, -1); // dilation - 1
```

小 dilation 时结果“看起来差不多”，大 dilation 直接错位。**所有跨库参数都要逐条对表，不能靠试**。

其他对齐项：

- padding 要拆 `paddingL` / `paddingR` 两份（KDNN 支持非对称），PyTorch 对称则两边同值；
- 输出形状按 `(in + padL + padR - effective_kernel) / stride + 1` 自己算，`effective_kernel = k + (k-1)*dilation`；
- unbatched 输入（`dim == spatial+1`）用 `unsqueeze(0)` 补 batch，算完 `squeeze(0)` 还原；
- 输出用 `at::empty` 造连续张量，返回前 `view_as(input)` 还原原始形状。

### 4. 类型与布局桥接

```cpp
at::kFloat/kBFloat16/kHalf/kChar/kInt
  → KDNN::Element::F32/BF16/F16/S8/S32
dim 1..5 → Layout::A/AB/ABC/ABCD/ABCDE
```

**维度超过 5 直接映射失败**，必须在 `getKDNNTensor` 里显式报错，而不是让底层返回一个错乱的 `TensorInfo`。

bias 缺省时构造 `KDNN::TensorInfo(Shape(0), type, Layout::A)` 占位，同时 `biasPtr = nullptr`，两者必须成对，不能只改一个。

### 5. 参数校验体系（kpex 的复用价值最高）

五项检查，逐张量执行：

| 检查 | 内容 | 失败信息示例 |
| --- | --- | --- |
| invalid values | NaN / Inf | `contains NaN at index ...` |
| contiguous | 内存是否连续 | `memory is not contiguous` |
| non empty | 元素数 > 0 | `param is empty` |
| non nested | 是否嵌套张量 | `tensor is nested` |
| shape matching | 与算子要求形状一致 | `shape mismatch, expected [64], got [32]` |

跳过逻辑的关键设计：**双重条件**才跳过——

```python
if not (is_allowed_empty and is_empty):
    run_full_five_checks()
```

白名单（如 `(nn.LayerNorm, "weight")`）只表示“**允许为空**”，不表示“非空也跳过”。因此 `elementwise_affine=True` 时 weight/bias 非空，自然走完整五项；`False` 时才跳过。这个语义如果写成单条件 `if is_allowed_empty: skip`，就会把所有 LayerNorm 权重校验悄悄关掉——是典型的“白名单滥用”。

结果落盘为 `kpex_check_report_*.txt`，每条含五个字段 + `overall_status`，可直接当验收证据。

### 6. 性能优化：先定位瓶颈，再改代码

大规模卷积性能差的四个真实原因，按收益排序：

1. **每次调用都重建 `ConvolutionLayerFWD`**，以及每次 `AUTO` 重新选算法 → 用 `(shape, stride, padding, dilation, groups, dtype, device)` 做 key 缓存层对象与算法；
2. **不必要的 `.contiguous()` 拷贝** → 先 `is_contiguous(MemoryFormat::Contiguous)` 判断；
3. **计算后才发现设备/dtype 不匹配** → 校验提前到入口，避免白算一遍；
4. **重复取 `size()`、重复构造 `Shape`** → 局部缓存，但这项收益远小于前三条。

注意事项：缓存层对象意味着**有状态**。多线程下必须加锁或按线程分桶；`UpdateOutputTensor` 这类接口如果底层不支持复用，就不要缓存层对象，只缓存算法。

## 四、构建与交付踩的坑

| 症状 | 根因 | 解法 |
| --- | --- | --- |
| `Could NOT find OpenMP_C`（仅 fuzz 配置） | 只设了 `OpenMP_CXX_*`，C 源参与编译时查 C 变量为空 | C/CXX 两套变量都设，且在 `find_package` 之前 |
| `openmp` 找不到但 gtest 正常 | 同上，test 配置只编 C++ | 同上；不要 `set(OpenMP_FOUND TRUE)` 伪造 |
| `kpex._C` 导入后符号缺失 | `.so` 被 `-fvisibility=hidden` 隐藏了导出符号 | 给必须导出的入口加 `visibility("default")`，或去掉 hidden |
| `git@gitee.com: port 22 timeout` | 企业网封 22 | 换 HTTPS 或 SSH over 443 |
| wheel 装完 import 失败 | 改了包内文件但用 `setup.py install` | 用 `bdist_wheel` / `python -m build --wheel`，改完用 `wheel pack` 重打 |

## 五、项目经验总结

1. **兼容层的核心不是“实现算子”，而是“解释语义”**。dilation、padding、unbatched、`normalized_shape` 这四处任一错位，性能再好也是错的。
2. **校验要能被追溯**。五项检查 + 报告文件，比口头“我测过了”有价值得多；白名单只能放宽“空值”，不能放宽“检查”。
3. **优化前先测量**。层对象重建、算法重选、隐式拷贝，这三项在大模型下才是主因；上来就改 kernel 往往白忙。
4. **缓存要设计 key 与生命周期**。少一个维度就会命中错误缓存；有状态对象要考虑线程安全。
5. **交付形态要闭环**。能编、能装、能 import、能跑对拍，四步都过才算完成。

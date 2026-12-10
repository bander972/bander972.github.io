---
title: 开发工作流与 Git 规范
date: 2026-12-04 11:06:30
author: 矢量薄荷
categories:
  - 工程方法论
  - 开发工作流
tags:
  - Git
  - 工作流
description: 开发工作流与 Git 规范
---

## 1. 环境与分工

| 环节 | 环境 | 说明 |
| --- | --- | --- |
| 编码 | Windows（Trae IDE） | 无 URMA 环境，只能做静态检查 |
| 编译 | Linux 目标机 | `./build.sh` |
| 实测 | Linux + UB 设备 | 单机自环 → 双节点 |

原则：**不在 Windows 上宣称“已编译通过”**。交付前明确标注“已完成静态检查 / 待 Linux 验证”。

## 2. 构建

### 2.1 通用步骤

```bash
rm -rf build            # 修改 CMake 查找逻辑后必须清理
./build.sh              # 或按编译器/构建类型分目录
./run_test.sh           # 自动遍历 tcp/ub × send/write/read
```

### 2.2 编译器切换

```bash
CC=clang CXX=clang++ ./build.sh
```

- 支持 GCC ≥ 11、Clang ≥ 14。
- `ENABLE_NATIVE_ARCH` 默认关闭，保证可移植。
- 不同编译器/构建类型使用独立 build 目录，避免缓存污染。

### 2.3 依赖布局

- 头文件：`/usr/include/ub/umdk/urma/`
- 库：`/usr/lib64/liburma.so`
- folly / wangle / fizz / fbthrift：可能为 getdeps 多前缀同级布局。

### 2.4 加固参数传递的三条铁律

2026-12 的排障补上了这一节。构建脚本里"写了"不等于二进制里"有"。

1. **编译选项与链接选项分家**：`-O2/-fPIC/-D_*` 走 `CMAKE_C_FLAGS`；`-Wl,-z,*` 走 `CMAKE_*_LINKER_FLAGS` 或 `target_link_options`。混放会让链接选项在 `gcc -c` 阶段被静默忽略。
2. **每个 `-z` 一个 `-Wl`**：`-Wl,-z,relro -Wl,-z,now -Wl,-z,noexecstack`；不要写成 `-Wl,-z,relro,-z,now`。
3. **变量名只有 `CMAKE_{EXE,SHARED,MODULE}_LINKER_FLAGS`**：`CMAKE_*_LINK_OPTIONS` 不存在，CMake 只给一条 `variables were not used` 警告就丢弃。

配套的验收动作（每次都做，不看脚本自述）：

```bash
make VERBOSE=1 2>&1 | tee build.log
grep -E 'cc .* -shared ' build.log            # so 的链接行有没有 -z now
readelf -d build/libxxx.so | grep -E 'BIND_NOW|FLAGS'
readelf -l build/libxxx.so | grep -A1 -E 'GNU_RELRO|GNU_STACK'
readelf -S build/libxxx.so | grep -E 'got.plt|rela.plt'   # 有 = 仍 lazy
```

完整排错链见 [构建与链接排错](/2026/12/04/05-构建与链接排错/)。

## 3. 测试流程

1. **单机自环**：验证设备、驱动、demo 功能。
2. **两节点**：
   - 先启动服务端，记录 `local_eid` / `uasid` / `jetty id`；
   - 客户端用服务端 EID 配置 `--peer-eid`；
   - 必要时显式 `--peer-uasid 0` 对齐内核值。
3. **连通性预验**：`urma_ping` 验证 fabric。
4. **功能测试**：基础连通、断链自动重连、服务端复活重连。
5. **性能测试**：warmup → 全档位 → 记录 P50/P95/P99/P99.9、RPS、Gbps、CPU。

## 4. 日志规范

- 排障日志统一前缀 `[ub-hs]`，输出到 **stderr**，避免污染 stdout 结果表。
- 服务端启动时同时打印两种 EID 格式，客户端可直接粘贴。
- 提供 `ub_eid_str` / `ub_jid_str` 辅助函数，把 EID 与 jetty 展开为可读字符串。
- 运行期打印统一英文，便于跨团队与工具解析。
- 排障完成后清理临时诊断打印，恢复超时默认值。

## 5. Git 工作流

### 5.1 分支

| 分支 | 用途 |
| --- | --- |
| `master` | 主分支 |
| `urma-folly-fbthrift` | fbthrift / folly 集成工作分支 |
| `rpc-urma-demo-standalone` | subtree split 生成的独立仓库分支 |

### 5.2 subtree 拆分

```bash
git subtree split --prefix=rpc-demo -b rpc-urma-demo-standalone
```

该分支会把 `rpc-demo` 下文件提升到仓库根目录，并保留相关提交历史。

### 5.3 处理 non-fast-forward

当本地 subtree 谱系与远端 master 不一致时，**禁止强推**。用 `commit-tree` 生成双父合并提交：

```bash
tree=$(git rev-parse <subtree-commit>^{tree})
merge=$(git commit-tree "$tree" \
  -p <subtree-commit> \
  -p origin/master \
  -m "merge subtree into master")
git push origin "$merge:master"
```

树内容保持不变，因此不会引入额外文件变更，同时满足快进要求。

### 5.5 安全

- 不把 PAT 写进命令历史或脚本。
- 推送完成后撤销并重新生成 PAT。
- 发现系统把 git 内部文件移入回收站时，先确认仓库完整性再继续操作。

### 5.6 提交前"三看"（2026-12 补充）

| 看什么 | 怎么确认 | 为什么 |
| --- | --- | --- |
| **参数是否真的生效** | 查 ELF 物证（`readelf`/`objdump`/`nm`），不看构建脚本 | 构建链有六站可丢参数，见 [05](/2026/12/04/05-构建与链接排错/) |
| **结论是否有证据** | 每条"已修复/已验证"后面能跟一条命令输出 | 避免把"看起来好了"写进提交说明 |
| **是否留下未验证项** | 在 README / PR 描述里显式列出"待验证" | 不把推断当事实交给下一个人 |

### 5.7 排障会话的收尾

一次排障结束时，产物不只是"修好了"，还应留下：

- 一条**能重放**的最短复现步骤；
- 一条**能证伪**的对照（回退修复后仍能复现）；
- 一份四问复盘（症状 / 假设与验证 / 根因 / 原则），模板见 [诊断推理与证据链](/2026/12/04/06-诊断推理与证据链/) 第八节。

只交代码不交判据，下一次同类问题会从零开始。

## 6. 交付物清单

- [ ] 源码与 `CMakeLists.txt`
- [ ] `build.sh`（支持编译器/构建类型）
- [ ] `run_test.sh`（自动遍历传输与模式）
- [ ] README（参数、部署、双节点步骤）
- [ ] 性能报告（口径说明、原始数据）
- [ ] 已知限制与后续计划

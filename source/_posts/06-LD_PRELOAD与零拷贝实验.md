---
title: LD_PRELOAD 网络劫持与零拷贝实验
date: 2026-12-04 10:14:39
author: 矢量薄荷
categories:
  - 系统与内核
  - 动态装载与链接
tags:
  - LD_PRELOAD
  - 零拷贝
  - Linux
description: LD_PRELOAD 网络劫持与零拷贝实验
---

> 时间跨度：2026-04 ~ 2026-09（零拷贝部分到 08-29）
> 关键词：LD_PRELOAD、GOT 覆写、objdump、sendfile、MSG_ZEROCOPY、io_uring、AF_XDP
> 定位：把“用户态替换 socket 行为”和“绕开内核拷贝”这两件事做成可复现的实验记录。

## 一、要解决的问题

目标场景是：上层业务跑在硬件私有协议栈上，需要在不改业务代码的前提下**切回原生 TCP**；同时评估零拷贝与内核旁路能把时延/CPU 压到什么程度。

两个约束决定了技术选型：

1. 业务代码不能改（否则就退化成重构）；
2. 需要能**随时切回**，所以劫持层必须可插拔、可回退。

## 二、实验一：单库劫持 socket 调用

```c
#define _GNU_SOURCE
#include <dlfcn.h>

static int (*real_socket)(int, int, int);

int socket(int domain, int type, int protocol) {
    if (!real_socket) real_socket = dlsym(RTLD_NEXT, "socket");
    if (domain == AF_INET && type == SOCK_STREAM) {
        // 走私有协议栈 / 或加统计、日志、故障注入
    }
    return real_socket(domain, type, protocol);
}
```

编译：

```bash
gcc -shared -fPIC -o libhook.so hook.c -ldl
LD_PRELOAD=./libhook.so ./app
```

要点：首次调用时惰性 `dlsym` 拿 `RTLD_NEXT`，避免递归；`_GNU_SOURCE` 必加。

## 三、实验二：两库叠加时的覆盖顺序

`LD_PRELOAD="a.so:b.so"` 时，解析顺序从左到右，**a 先命中**。如果 a 的实现里又 `dlsym(RTLD_NEXT, "socket")`，拿到的是 b 的实现；b 再 `RTLD_NEXT` 拿到 libc。于是形成：

```
APP → a.so → b.so → libc
```

这个链路本身没问题，但一旦 a 在初始化时把 `socket` 地址存成函数指针（而不是每次走 PLT），后续再 `LD_PRELOAD` 第三个库也不会生效——**函数指针绕过了符号解析**。

## 四、实验三：三库叠加 + GOT 覆写

要让 c.so 真正插到 b 和 libc 之间，只能改 b 的 GOT：

```c
__attribute__((constructor))
static void patch_b_got(void) {
    void* h = dlopen("libb.so", RTLD_NOW | RTLD_NOLOAD);  // 只取已加载句柄
    if (!h) return;
    void** slot = (void**)dlsym(h, "socket");              // 指向 b 的 GOT 槽
    if (slot) *slot = (void*)my_socket;                    // 覆写
}
```

最终链路：

```
APP ─PLT─> a.so ─函数指针─> b.so[GOT 已改写] ─> c.so ─RTLD_NEXT─> libc
```

### 这个实验得到的四条硬规则

| 规则 | 原因 |
| --- | --- |
| c.so 必须在 b.so 之后加载 | `RTLD_NOLOAD` 只能取已加载句柄 |
| 劫持写在 `constructor` | 晚于 `main` 时 b 可能已经初始化并缓存了指针 |
| 必须成组替换 `socket/connect/send/recv/close` | 半套替换会导致 fd 语义分裂（原生 fd 混私有栈 fd） |
| 判断“是否真的劫持成功”要反汇编确认 | 编译器可能把调用内联/优化掉，逻辑上“应该走 hook”不等于实际走 hook |

## 五、用 objdump 确认函数本体

```bash
nm -D libhook.so | grep socket                       # 确认导出（T）
objdump -T libhook.so | grep socket                  # 动态符号入口地址
objdump -d libhook.so | grep -A50 "<socket>:"        # 尖括号的是本体
```

- `<socket>:` 才是函数定义；`bl socket@plt` 只是调用桩；
- ARM64 + PIC 动态库里大量 `bl` 是 PLT 延迟绑定的正常形态，不是“重复定义”；
- 要从一段反汇编里排除跳转干扰，用 `--start-address/--stop-address` 锁定区间。

## 六、实验四：零拷贝套件

做了 6 组对照，全部以“同一份 512 MB 文件发送”为基准：

| 组 | 手段 | CPU 拷贝 | 实测观察 |
| --- | --- | --- | --- |
| 1 | `read` + `write` | 2 | 基线，CPU 占用最高 |
| 2 | `mmap` + `write` | 1 | 大文件下 page fault 有额外开销 |
| 3 | `sendfile` | 0 | 最稳，收益最直接 |
| 4 | `splice`（file→pipe→socket） | 0 | 需要 pipe 中转，适合任意 fd |
| 5 | `MSG_ZEROCOPY` | 0 | 收益可见，但生命周期管理复杂 |
| 6 | `io_uring` + 注册缓冲 + `O_DIRECT` | 0 | 吞吐最高，实现最复杂 |

### `MSG_ZEROCOPY` 的完成通知

```c
setsockopt(fd, SOL_SOCKET, SO_ZEROCOPY, &one, sizeof(one));
send(fd, buf, len, MSG_ZEROCOPY);
// 之后必须从 MSG_ERRQUEUE 读 SO_EE_ORIGIN_ZEROCOPY 通知，才能回收 buf
```

`send` 成功只代表提交成功。提前释放 `buf` → DMA 读已释放内存 → 偶发脏数据/崩溃，几乎无法稳定复现。

### `io_uring` 三个真实故障

1. **submit 数量不匹配**：入队 3 个 SQE 只 submit 1 个，剩下两个永远不执行，程序表现为“卡住但不报错”；
2. **SQ 环溢出**：环只有 8 槽却一次灌 64 个 SQE，未消费的槽被覆盖，请求静默丢失；
3. **`ring_mask` 可移植性**：不要依赖 `off.ring_mask` 字段，本地用 `entries - 1`。

配套的正确姿势：按环容量分批提交，每批 submit 与入队数量一致，用 `cqe` 数量做流控。

## 七、实验五：AF_XDP 内核旁路

架构：`UMEM` 划分帧 → 四组环（Fill / Completion / RX / TX）→ `bind` 到指定队列 → 轮询收发。XDP 程序侧用 `bpf_redirect_map` 把目标流量重定向到 xsk。

- 全程纯 syscall，不依赖 libbpf，适合受限环境；
- 需要驱动支持与队列绑定，共享网卡环境不适合直接上；
- DPDK 是同一思路的极端版：驱动搬用户态、独占网卡、绑核轮询，吞吐极限更高但通用性差。

**验证状态说明**：实验代码是在无目标硬件的环境下写的，按内核 UAPI 头逐行核对，未在真机编译运行。这类交付必须明确写“未验证”，否则后续排查会被误导。

## 八、验证与回归方法

1. **双模式 demo**：`./demo server` / `./demo client`，覆盖 `socket/bind/listen/accept/connect/send/recv/read/close` 全套调用点；
2. **链路日志**：每个 hook 打一行 `[hook] <func> ...`，确认实际走了哪条路径；
3. **回退测试**：`LD_PRELOAD` 置空后跑同一 demo，确认行为回到基线；
4. **性能对照**：同一 demo 在 hook / 原生两种模式下各跑 5 轮，比较 QPS、p99、CPU。

## 九、结论

- **`LD_PRELOAD` 的能力边界由“符号怎么被解析”决定**，不是由环境变量顺序决定。函数指针、`dlopen` 句柄、直接 `syscall()` 都能绕过它。
- **零拷贝的难点在内存生命周期**，不在 syscall 本身；`MSG_ZEROCOPY` 与 `io_uring` 的坑几乎都出在“谁还能读写这块内存”。
- **旁路方案要匹配硬件与权限**，AF_XDP/DPDK 在共享环境里不可行。
- **未验证的实验要如实标注**，这是可复现性的底线。

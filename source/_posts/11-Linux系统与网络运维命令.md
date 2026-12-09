---
title: 11 · Linux 系统与网络运维命令
date: 2026-12-08 15:20:50
author: 矢量薄荷
categories:
  - 系统与内核
  - Linux 运维
tags:
  - Linux
  - 运维
  - 网络
description: 11 · Linux 系统与网络运维命令
---

> **来源**：云端 Kimi chat 会话（2024-05 ~ 2025-11）。
> **证据等级**：AI 问答记录，命令以本机发行版实测为准。
> **覆盖会话**：2024-05-22 统计文件数、2024-11-09 DHCP可靠性、2024-11-20 PCIe、2025-01-02（su/unrar/解压/用户切换）、解除镜像挂载、PyTorch2.5 aten（yum/挂载）、解除镜像挂载（ps/yum/x11/pip代理）、2025-04（tar）、2025-06（df-du）、2025-08（虚拟机ping不通系列）、2025-10-09 SSH过期、2025-10-20 ssh host key。

---

## 1. 文件与磁盘

- 统计文件数：`find . -type f | wc -l`（递归）；`find /path -type f | wc -l` 指定目录。
- 解压 rar：装 `unrar`（Ubuntu `apt install unrar`；CentOS 先 `yum install epel-release` 再 `yum install unrar`；Fedora `dnf install unrar`），用 `unrar x file.rar` 解压。
- tar：`tar -xvf` 解压、`-cvf` 打包、`-z` gzip、`-tf` 查看内容。
- `df -h`（文件系统用量）vs `du -sh dir`（目录占用）vs `ls -lh`；df 满但 du 找不到大文件 → 可能有 deleted-but-open 文件，用 `lsof | grep deleted` 查。
- 挂载/卸载：`mount`/`umount`；卸载提示忙：`lsof` 或 `fuser -vm` 找占用进程；`/etc/fstab` 持久化挂载。
- 输出重定向：`>` 覆盖、`>>` 追加、`2>` 标准错误、`2>&1` 合并。

## 2. 进程与用户

- 用户切换：`su` / `su -`（加 `-` 加载目标用户环境）、`su - username`；`sudo` 临时提权；`sudo -l` 看可执行命令。
- 查进程：`ps -p <pid> -o pid,comm` 按 PID 看进程名；`ps aux | grep xxx`；Windows 对应 `tasklist`。
- 获取当前程序名（C 语言）：`readlink("/proc/self/exe", buf, len)`。
- 查端口：`netstat -tlnp` / `ss -tlnp` / `lsof -i :port`。
- Python 取进程号：`os.getpid()`。

## 3. 网络原理与排障

### 3.1 DHCP 可靠性
- DHCP 基于 UDP（四次交互 Discover/Offer/Request/Ack），通过地址分配唯一性 + 租约管理保证"可靠分配"；单点风险靠多服务器/故障转移缓解；替代方案：静态 IP、BOOTP、APIPA、PPPoE。
- TCP 可靠面向连接、IP 无连接不可靠——DHCP 跑在 UDP 上但自身机制保证配置正确下发。

### 3.2 PCIe 与降 lane（网卡视角）
- PCIe：高速串行点对点总线，取代 PCI/PCI-X/AGP；5.0 单通道 32 GT/s，6.0 64 GT/s。
- 降 lane 原因：① 链路训练（LTSSM）协商取双方最小宽度，信号质量差的 lane 自动禁用；② 信号完整性/均衡问题；③ 网卡硬件设计或配置限制；④ 电源管理节能策略；⑤ 固件/BIOS/驱动限制。后果：可用带宽减半，直接限制网卡吞吐。

### 3.3 虚拟机网络排障（反复出现的系列）
- 虚拟机 ping 不通：先查防火墙（`ping error`/`ping filtered` 是被过滤的典型表现）；同 MAC 地址冲突（两台虚拟机同 MAC 会互相干扰）；桥接模式下查网桥与网关 IP 是否同网段。
- 跨服务器虚拟机通信：确认两边宿主机的二层/三层连通、VLAN/网桥配置一致、网关可达。
- 网桥网关 IP 查询：桥接网络里看宿主侧 `ip addr` 的 br 接口或路由器 DHCP 分配记录。

### 3.4 SSH
- 连接保活/超时（服务端 `/etc/ssh/sshd_config`）：`ClientAliveInterval 300`（每 300 秒发一次保活）× `ClientAliveCountMax 2`（两次无响应断开）= 600 秒超时；改完 `systemctl reload sshd`。客户端侧对应 `ServerAliveInterval`。
- `UpdateHostkeys is disabled because the host key is not trusted`：`ssh-keygen -R <hostname>` 删除 `~/.ssh/known_hosts` 里旧条目（或手动编辑该文件删对应行），重新 `ssh` 确认新 host key。
- x11 转发问题：检查 `sshd_config` 的 X11Forwarding 与本地 `-X/-Y` 参数。

## 4. 系统与硬件概念速查

- NUMA：CPU+本地内存组成节点，访问本地内存最快，跨节点慢；相关命令 `numactl`（绑核绑内存）、`numastat`（本地命中率）；`numactl -C out of range` 表示核号超范围。
- 层级换算：Socket（物理插槽）→ Die（晶片，MCM 封装可含多个）→ Cluster（ARM 上一组共享 L3 缓存标签的同构核，调度上避免跨 cluster 以复用缓存）→ Core → Thread（超线程逻辑核）。
- hugepage：大页内存减少 TLB miss，适合大内存高性能场景。
- EC 芯片（Embedded Controller）：笔记本单片机，管键盘/触摸板/电源时序/风扇/电池，关机也工作，经 eSPI/LPC 与 CPU 通信。
- SM2：国密椭圆曲线算法，公钥/私钥与签名验签流程。
- 安全 SRAM：芯片内受保护的片上存储，用于密钥等敏感数据。
- GPU vs CPU 微架构：GPU 众核高吞吐（SIMT、海量线程掩盖延迟），CPU 少核强单线程（乱序、大缓存、复杂控制）。

## 5. 性能与资源观测命令

- `perf`：`perf stat`（计数器总览）/`perf top`（实时热点）/`perf record -g` + `perf report`（调用栈报告）/`perf annotate`（源码级）；权限 `sysctl kernel.perf_event_paranoid=-1`。
- `numastat`、`numactl --hardware` 看 NUMA 拓扑；`taskset`/`numactl -C` 绑核。
- `ulimit -a` 看资源限制（栈大小、打开文件数等）；OMP 线程资源错误（`Error #34`）常与 stack/ulimit 相关。
- `sysctl -w kernel.core_pattern=...` 配 core dump 位置；`ulimit -c unlimited` 开启。
- `dnf debuginfo-install <pkg>` 装调试符号（先 `dnf config-manager --set-enabled debug`）。
- `readelf`/`nm`/`objdump` 看二进制与符号表（`strings lib.so | grep GLIBCXX` 查库版本）。

## 6. yum / pip / conda 速查

- yum 卡住：别的 yum 在跑（`ps` 查）或删 `/var/run/yum.pid`；`yum clean all && yum makecache` 重建缓存；`createrepo` 做本地源；`yum list installed` 查已装。
- pip：`pip list`；代理失败 `ProxyError`/DNS `Errno -2` → `pip install --proxy=http://host:port` 或换清华镜像源；大型库 import 占用大内存（torch/tensorflow 预初始化资源）属正常。
- conda：`conda deactivate`；`conda env remove -n 名`；`conda create --clone` 的克隆环境独立互不影响。
- `LD_LIBRARY_PATH` 多路径 `:` 分隔，调试动态库找不到时最常改它。

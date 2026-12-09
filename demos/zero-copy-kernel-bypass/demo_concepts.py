#!/usr/bin/env python3
"""
========================================
零拷贝与内核 Bypass 概念演示 (Python)
========================================

本脚本用纯 Python 演示零拷贝和内核 Bypass 的核心概念，
无需 Linux 特定 API，可在任何平台运行。

核心概念可视化：
1. 数据拷贝路径对比
2. 内存映射模拟
3. 批处理优化效果
4. 环形缓冲区工作原理
"""

import os
import time
import tempfile
from typing import Optional


class DataPathVisualizer:
    """可视化数据在不同技术下的传输路径"""

    @staticmethod
    def traditional_copy():
        print("\n【传统 read/write 数据流】")
        print("  磁盘 → [DMA拷贝] → 内核页缓存 → [CPU拷贝] → 用户态buffer")
        print("  用户态buffer → [CPU拷贝] → 内核socket buffer → [DMA拷贝] → 网卡")
        print("  ├─ 拷贝次数: 4次 (2次DMA + 2次CPU)")
        print("  ├─ 上下文切换: 4次 (read进入内核, read返回, write进入内核, write返回)")
        print("  └─ CPU参与度: 高 (需要把数据从内核搬到用户态，再搬回内核)")

    @staticmethod
    def mmap_copy():
        print("\n【mmap 零拷贝数据流】")
        print("  磁盘 → [DMA拷贝] → 内核页缓存 ←── 共享 ──→ 用户态虚拟地址空间")
        print("  内核页缓存 → [CPU拷贝] → 内核socket buffer → [DMA拷贝] → 网卡")
        print("  ├─ 拷贝次数: 3次 (减少了用户态↔内核的CPU拷贝)")
        print("  ├─ 上下文切换: 4次 (mmap + write)")
        print("  └─ CPU参与度: 中 (仍然需要CPU参与socket buffer拷贝)")

    @staticmethod
    def sendfile_copy():
        print("\n【sendfile 零拷贝数据流】")
        print("  磁盘 → [DMA拷贝] → 内核页缓存 → [CPU拷贝] → 内核socket buffer → [DMA拷贝] → 网卡")
        print("  ├─ 拷贝次数: 2次 (DMA + DMA，数据不经过用户态)")
        print("  ├─ 上下文切换: 2次 (单次 sendfile 系统调用)")
        print("  ├─ CPU参与度: 低 (CPU只负责更新页表和描述符)")
        print("  └─ 限制: 要求源是文件，目标是 socket")

    @staticmethod
    def splice_copy():
        print("\n【splice 零拷贝数据流】")
        print("  文件fd → 管道(fd) → 目标fd (全部在内核态完成)")
        print("  ├─ 拷贝次数: 0次CPU拷贝 (纯内核态数据移动)")
        print("  ├─ 上下文切换: 2次 (单次 splice 系统调用)")
        print("  ├─ CPU参与度: 极低 (只是移动页表引用)")
        print("  └─ 限制: 要求其中一端是管道")

    @staticmethod
    def kernel_bypass():
        print("\n【内核 Bypass (AF_XDP/DPDK) 数据流】")
        print("  网卡DMA → [用户态内存] → 应用程序直接处理")
        print("  ├─ 拷贝次数: 0次 (网卡直接写入用户态内存)")
        print("  ├─ 上下文切换: 0次 (无系统调用)")
        print("  ├─ CPU参与度: 极低 (应用直接处理DMA区域)")
        print("  └─ 延迟: <1μs (vs 传统方式的 5-10μs)")


class RingBufferDemo:
    """演示无锁环形缓冲区 (Lock-Free Ring Buffer)"""

    def __init__(self, size: int = 16):
        self.size = size
        self.buffer = [None] * size
        self.write_idx = 0
        self.read_idx = 0

    def is_empty(self) -> bool:
        return self.write_idx == self.read_idx

    def is_full(self) -> bool:
        return (self.write_idx + 1) % self.size == self.read_idx

    def enqueue(self, data: bytes) -> bool:
        """生产者：入队"""
        if self.is_full():
            print(f"  [生产者] 缓冲区满，丢包! (write={self.write_idx}, read={self.read_idx})")
            return False
        self.buffer[self.write_idx] = data
        # 内存屏障语义：先写数据，再更新索引
        self.write_idx = (self.write_idx + 1) % self.size
        print(f"  [生产者] 写入数据包 ({len(data)} bytes) → slot[{self.write_idx-1}]")
        return True

    def dequeue(self) -> Optional[bytes]:
        """消费者：出队"""
        if self.is_empty():
            return None
        data = self.buffer[self.read_idx]
        self.read_idx = (self.read_idx + 1) % self.size
        print(f"  [消费者] 读取数据包 ({len(data)} bytes) ← slot[{self.read_idx-1}]")
        return data

    def visualize(self):
        print(f"\n  环形缓冲区状态 [size={self.size}]:")
        print(f"  write_idx={self.write_idx}, read_idx={self.read_idx}")
        line = "  ["
        for i in range(self.size):
            if i == self.read_idx == self.write_idx:
                line += " . "  # 空
            elif i == self.read_idx:
                line += " R "  # 读取位置
            elif i == self.write_idx:
                line += " W "  # 写入位置
            elif self.buffer[i] is not None:
                line += " * "  # 有数据
            else:
                line += " _ "  # 空槽
        line += "]"
        print(line)


def demo_ring_buffer():
    """演示环形缓冲区工作原理"""
    print("\n" + "="*60)
    print("演示: 无锁环形缓冲区 (AF_XDP/DPDK 核心机制)")
    print("="*60)

    ring = RingBufferDemo(size=8)

    print("\n--- 初始状态 ---")
    ring.visualize()

    print("\n--- 网卡DMA写入 5 个包 ---")
    for i in range(5):
        packet = f"Packet-{i}".encode()
        ring.enqueue(packet)
    ring.visualize()

    print("\n--- 用户态读取 3 个包 ---")
    for _ in range(3):
        ring.dequeue()
    ring.visualize()

    print("\n--- 网卡DMA再写入 5 个包 (其中 2 个因满而丢失) ---")
    for i in range(5, 10):
        packet = f"Packet-{i}".encode()
        ring.enqueue(packet)
    ring.visualize()

    print("\n--- 读取所有剩余包 ---")
    count = 0
    while not ring.is_empty():
        ring.dequeue()
        count += 1
    print(f"共读取 {count} 个包")
    ring.visualize()


def demo_batching():
    """演示批处理优化效果"""
    print("\n" + "="*60)
    print("演示: 批处理 I/O 优化")
    print("="*60)

    # 创建测试文件
    test_size = 10 * 1024 * 1024  # 10MB
    with tempfile.NamedTemporaryFile(delete=False, mode='wb') as f:
        f.write(os.urandom(test_size))
        temp_path = f.name

    try:
        # 1. 逐字节读取 (模拟极端低效)
        start = time.perf_counter()
        with open(temp_path, 'rb') as f:
            while f.read(1):
                pass
        time_byte = time.perf_counter() - start

        # 2. 4KB 块读取 (批处理)
        start = time.perf_counter()
        with open(temp_path, 'rb') as f:
            while f.read(4096):
                pass
        time_batch = time.perf_counter() - start

        # 3. 一次性读取
        start = time.perf_counter()
        with open(temp_path, 'rb') as f:
            f.read()
        time_bulk = time.perf_counter() - start

        print(f"\n文件大小: {test_size / 1024 / 1024:.1f} MB")
        print(f"\n性能对比:")
        print(f"  逐字节读取:  {time_byte*1000:.2f} ms ({test_size} 次系统调用)")
        print(f"  4KB块读取:   {time_batch*1000:.2f} ms ({test_size//4096} 次系统调用)")
        print(f"  一次性读取:  {time_bulk*1000:.2f} ms (1 次系统调用)")
        print(f"\n  批处理提升: {time_byte/time_batch:.0f}x")
        print(f"  一次性提升: {time_byte/time_bulk:.0f}x")

    finally:
        os.unlink(temp_path)


def demo_memory_pool():
    """演示内存池概念"""
    print("\n" + "="*60)
    print("演示: 内存池 (Memory Pool)")
    print("="*60)

    print("\n传统 malloc/free 的问题:")
    print("  - 每次分配都需要系统调用 brk/mmap")
    print("  - 内存碎片导致缓存不友好")
    print("  - 多线程竞争全局锁")

    print("\n内存池解决方案:")
    print("  1. 预分配一大块内存 (如 1GB HugePage)")
    print("  2. 切分成固定大小的 chunk")
    print("  3. 使用栈/LIFO 管理空闲 chunk")
    print("  4. 分配/释放只需移动指针 (O(1))")

    # 简单模拟
    pool_size = 100
    pool = [bytearray(1024) for _ in range(pool_size)]
    free_list = list(range(pool_size))  # 所有 chunk 初始空闲

    print(f"\n--- 预分配内存池: {pool_size} chunks x 1KB ---")
    print(f"空闲列表: {len(free_list)} 个")

    # 模拟分配
    allocated = []
    for i in range(5):
        idx = free_list.pop()
        allocated.append(idx)
        print(f"  分配 chunk[{idx}]，空闲: {len(free_list)}")

    # 模拟释放
    for idx in allocated[:3]:
        free_list.append(idx)
        print(f"  释放 chunk[{idx}]，空闲: {len(free_list)}")

    print("\n内存池优势:")
    print("  ✓ 零系统调用 (分配时)")
    print("  ✓ 缓存友好 (内存连续)")
    print("  ✓ 可做到无锁 (每个线程一个 pool)")
    print("  ✓ DPDK/HugePage 的基础")


def demo_zero_copy_concept():
    """用 Python 演示零拷贝概念 (实际 mmap)"""
    print("\n" + "="*60)
    print("演示: 零拷贝文件传输 (内存映射)")
    print("="*60)

    # 创建测试文件
    test_size = 100 * 1024 * 1024  # 100MB
    with tempfile.NamedTemporaryFile(delete=False, mode='wb') as f:
        f.write(b'X' * test_size)
        src_path = f.name
    dst_path = src_path + ".copy"

    try:
        # 传统方式
        start = time.perf_counter()
        with open(src_path, 'rb') as src, open(dst_path, 'wb') as dst:
            while True:
                chunk = src.read(65536)
                if not chunk:
                    break
                dst.write(chunk)
        time_traditional = time.perf_counter() - start
        os.unlink(dst_path)

        # mmap 方式 (Python 的零拷贝近似)
        start = time.perf_counter()
        with open(src_path, 'rb') as src, open(dst_path, 'wb') as dst:
            import mmap
            with mmap.mmap(src.fileno(), 0, access=mmap.ACCESS_READ) as mm:
                dst.write(mm)
        time_mmap = time.perf_counter() - start
        os.unlink(dst_path)

        print(f"\n文件大小: {test_size / 1024 / 1024:.0f} MB")
        print(f"\n传统方式 (read/write):  {time_traditional*1000:.2f} ms")
        print(f"mmap 方式:              {time_mmap*1000:.2f} ms")
        print(f"\n性能提升: {time_traditional/time_mmap:.1f}x")

    finally:
        os.unlink(src_path)
        if os.path.exists(dst_path):
            os.unlink(dst_path)


def main():
    print("="*60)
    print("  零拷贝与内核 Bypass 概念演示 (Python)")
    print("="*60)

    # 1. 数据路径可视化
    print("\n" + "="*60)
    print("数据拷贝路径对比")
    print("="*60)
    visualizer = DataPathVisualizer()
    visualizer.traditional_copy()
    visualizer.mmap_copy()
    visualizer.sendfile_copy()
    visualizer.splice_copy()
    visualizer.kernel_bypass()

    # 2. 环形缓冲区
    demo_ring_buffer()

    # 3. 批处理优化
    demo_batching()

    # 4. 内存池
    demo_memory_pool()

    # 5. 零拷贝概念
    demo_zero_copy_concept()

    print("\n" + "="*60)
    print("总结: 性能优化层次")
    print("="*60)
    print("""
第1层 - 算法优化: O(n²) → O(n log n)
第2层 - 批处理:   减少系统调用次数
第3层 - 零拷贝:   减少数据拷贝次数 (sendfile/splice)
第4层 - 内核Bypass: 绕过整个内核协议栈 (io_uring/AF_XDP/DPDK)

实际应用:
  - Nginx: sendfile + tcp_nopush (零拷贝发送静态文件)
  - Kafka: sendfile 传输日志段
  - Redis: 内存池 + 事件循环
  - DPDK:  电信级 100Gbps 包处理
    """)


if __name__ == "__main__":
    main()

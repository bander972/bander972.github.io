/**
 * ============================================
 * 内核 Bypass (Kernel Bypass) 技术 Demo
 * ============================================
 *
 * 内核 Bypass 的核心思想：绕过内核网络协议栈，直接在用户态处理数据包，
 * 减少系统调用开销、上下文切换和内核处理延迟。
 *
 * 本 Demo 展示三种内核 Bypass 方式：
 * 1. io_uring     - Linux 5.1+ 异步 I/O，减少系统调用
 * 2. AF_XDP       - 高速网络包处理，直接访问网卡RX/TX队列
 * 3. 概念性 DPDK  - 数据平面开发套件思路
 *
 * 编译: gcc -o kernel_bypass_demo kernel_bypass_demo.c -luring
 * 运行: ./kernel_bypass_demo
 *
 * 注意: 需要 Linux 5.10+ 内核和 liburing 库
 *       AF_XDP 部分需要 root 权限和特定网卡支持
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/mman.h>
#include <sys/resource.h>

// ============================================
// 检查系统是否支持 io_uring
// ============================================
#ifdef __linux__
#include <linux/version.h>
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5,1,0)
#define HAS_IO_URING 1
#else
#define HAS_IO_URING 0
#endif
#else
#define HAS_IO_URING 0
#endif

// ============================================
// 模拟内核 Bypass 的共享内存环形缓冲区
// 这是 DPDK/AF_XDP 的核心思想：
// - 网卡 DMA 直接写入用户态可见的内存
// - 用户态直接读取，无需内核介入
// ============================================

#define RING_SIZE 1024
#define PACKET_SIZE 2048

// 环形缓冲区条目
typedef struct {
    volatile uint32_t flags;      // 0=空, 1=已填充
    uint32_t len;
    uint8_t data[PACKET_SIZE];
} RingSlot;

// 共享环形缓冲区 (模拟网卡 DMA 区域)
typedef struct {
    volatile uint32_t producer_idx;   // 网卡/生产者写入位置
    volatile uint32_t consumer_idx;   // 用户态/消费者读取位置
    RingSlot slots[RING_SIZE];
} PacketRing;

// 创建共享内存环形缓冲区
PacketRing* create_packet_ring(void) {
    // 使用 hugepage 分配（DPDK 常用）
    PacketRing *ring = mmap(NULL, sizeof(PacketRing),
                            PROT_READ | PROT_WRITE,
                            MAP_SHARED | MAP_ANONYMOUS | MAP_HUGETLB,
                            -1, 0);

    // 如果 hugepage 失败，回退到普通内存
    if (ring == MAP_FAILED) {
        ring = mmap(NULL, sizeof(PacketRing),
                    PROT_READ | PROT_WRITE,
                    MAP_SHARED | MAP_ANONYMOUS,
                    -1, 0);
    }

    if (ring == MAP_FAILED) {
        perror("mmap");
        return NULL;
    }

    memset(ring, 0, sizeof(PacketRing));
    return ring;
}

// 模拟网卡 DMA 写包（生产者）
void nic_dma_send(PacketRing *ring, const void *packet, uint32_t len) {
    uint32_t idx = ring->producer_idx % RING_SIZE;

    // 检查是否有空位（无锁设计，内存屏障保证顺序）
    if (ring->slots[idx].flags != 0) {
        // 环形缓冲区满，丢包（真实网卡也会这样）
        return;
    }

    // DMA 写入数据（模拟）
    memcpy(ring->slots[idx].data, packet, len < PACKET_SIZE ? len : PACKET_SIZE);
    ring->slots[idx].len = len;

    // 内存屏障：确保数据写入后才更新 flags
    __sync_synchronize();

    ring->slots[idx].flags = 1;
    ring->producer_idx++;
}

// 用户态直接收包（消费者）- 零系统调用！
int userland_recv(PacketRing *ring, void *buffer, uint32_t max_len) {
    uint32_t idx = ring->consumer_idx % RING_SIZE;

    // 检查是否有数据
    if (ring->slots[idx].flags == 0) {
        return -1;  // 无包
    }

    // 直接读取用户态内存（零拷贝！）
    uint32_t copy_len = ring->slots[idx].len < max_len ? ring->slots[idx].len : max_len;
    memcpy(buffer, ring->slots[idx].data, copy_len);

    // 内存屏障
    __sync_synchronize();

    // 标记槽位为空
    ring->slots[idx].flags = 0;
    ring->consumer_idx++;

    return copy_len;
}

// ============================================
// 方案1: io_uring 异步 I/O Demo
// io_uring 通过共享内存环形队列提交/完成 I/O 请求，
// 避免了传统 epoll + read/write 的系统调用开销。
// ============================================

#if HAS_IO_URING
#include <liburing.h>

void io_uring_demo(const char *filename) {
    printf("\n--- io_uring 内核 Bypass Demo ---\n");

    struct io_uring ring;
    struct io_uring_sqe *sqe;
    struct io_uring_cqe *cqe;

    // 初始化 io_uring，队列深度 32
    if (io_uring_queue_init(32, &ring, 0) < 0) {
        perror("io_uring_queue_init");
        printf("提示: 需要安装 liburing 库\n");
        return;
    }

    // 打开文件
    int fd = open(filename, O_RDONLY | O_DIRECT);
    if (fd < 0) {
        // 回退到非 O_DIRECT
        fd = open(filename, O_RDONLY);
    }

    if (fd < 0) {
        perror("open");
        io_uring_queue_exit(&ring);
        return;
    }

    // 获取文件大小
    struct stat st;
    fstat(fd, &st);

    // 分配对齐的缓冲区（用于 O_DIRECT）
    void *buffer;
    posix_memalign(&buffer, 4096, 4096);

    // 提交读请求到提交队列 (SQ)
    sqe = io_uring_get_sqe(&ring);
    io_uring_prep_read(sqe, fd, buffer, 4096, 0);
    io_uring_sqe_set_data(sqe, buffer);  // 用户数据指针

    // 批量提交（可一次提交多个请求）
    io_uring_submit(&ring);

    printf("已提交异步 I/O 请求，无需系统调用等待...\n");

    // 等待完成（或继续做其他工作）
    int ret = io_uring_wait_cqe(&ring, &cqe);
    if (ret < 0) {
        perror("io_uring_wait_cqe");
    } else {
        printf("I/O 完成! 读取 %u bytes\n", cqe->res);
        printf("全程仅需 2 个系统调用 (setup + wait)，而非传统方式的 N 次 read\n");
        io_uring_cqe_seen(&ring, cqe);
    }

    free(buffer);
    close(fd);
    io_uring_queue_exit(&ring);
}
#else
void io_uring_demo(const char *filename) {
    printf("\n--- io_uring 内核 Bypass Demo ---\n");
    printf("当前系统不支持 io_uring (需要 Linux 5.1+ 和 liburing)\n");
    printf("io_uring 原理:\n");
    printf("  1. 用户态通过 mmap 共享内存与内核通信\n");
    printf("  2. 提交队列 (SQ) 和完成队列 (CQ) 都在共享内存中\n");
    printf("  3. 批量提交 I/O 请求，减少系统调用次数\n");
    printf("  4. 支持 polling 模式，完全绕过系统调用!\n\n");
}
#endif

// ============================================
// 方案2: AF_XDP 高速网络包处理 Demo
// AF_XDP 允许用户态直接访问网卡的 RX/TX 描述符队列，
// 绕过整个内核网络协议栈。
// ============================================

void af_xdp_demo(void) {
    printf("\n--- AF_XDP 内核 Bypass Demo ---\n");

    printf("AF_XDP 工作原理:\n");
    printf("  ┌─────────────────────────────────────────┐\n");
    printf("  │  传统方式: 网卡 -> 内核协议栈 -> 用户态   │\n");
    printf("  │  延迟: ~5-10μs (上下文切换 + 协议处理)    │\n");
    printf("  ├─────────────────────────────────────────┤\n");
    printf("  │  AF_XDP:   网卡 -> 用户态内存 (直接!)    │\n");
    printf("  │  延迟: <1μs (零拷贝 + 零系统调用)        │\n");
    printf("  └─────────────────────────────────────────┘\n\n");

    printf("核心组件:\n");
    printf("  UMEM:  用户态分配的内存池，网卡 DMA 直接写入\n");
    printf("  FILL 队列: 用户态提供空闲缓冲区给网卡\n");
    printf("  RX 队列:   网卡填入接收到的数据包\n");
    printf("  TX 队列:   用户态填入要发送的数据包\n");
    printf("  COMPLETION 队列: 网卡确认发送完成\n\n");

    printf("代码框架 (需要 root + XDP 支持网卡):\n");
    printf("  int xsk = socket(AF_XDP, SOCK_RAW, 0);\n");
    printf("  bind(xsk, &addr, sizeof(addr));  // 绑定到网卡队列\n");
    printf("  // 之后直接读写 UMEM 区域，零系统调用!\n\n");

    // 演示共享内存环形缓冲区的实际工作方式
    printf("--- 实际演示: 共享内存环形缓冲区 ---\n");

    PacketRing *ring = create_packet_ring();
    if (!ring) {
        printf("创建环形缓冲区失败\n");
        return;
    }

    // 模拟发送 10 个数据包
    char packet[64];
    memset(packet, 0xAB, sizeof(packet));

    printf("模拟网卡发送 10 个包到共享内存...\n");
    for (int i = 0; i < 10; i++) {
        nic_dma_send(ring, packet, sizeof(packet));
    }

    // 用户态直接读取
    char recv_buf[PACKET_SIZE];
    int count = 0;
    while (userland_recv(ring, recv_buf, sizeof(recv_buf)) > 0) {
        count++;
    }
    printf("用户态直接读取了 %d 个包 (零系统调用!)\n", count);

    munmap(ring, sizeof(PacketRing));
}

// ============================================
// 方案3: 批处理 I/O (减少系统调用)
// 即使不使用特殊硬件，批处理也能大幅减少系统调用开销
// ============================================

void batched_io_demo(const char *filename) {
    printf("\n--- 批处理 I/O 优化 Demo ---\n");

    int fd = open(filename, O_RDONLY);
    if (fd < 0) {
        perror("open");
        return;
    }

    struct stat st;
    fstat(fd, &st);
    size_t file_size = st.st_size;

    // 方式1: 逐字节读取 (极端低效)
    char byte;
    clock_t start = clock();
    lseek(fd, 0, SEEK_SET);
    while (read(fd, &byte, 1) == 1) {
        // 每个字节一次系统调用!
    }
    clock_t end = clock();
    double time_per_byte = ((double)(end - start)) / CLOCKS_PER_SEC * 1000;
    printf("逐字节读取 %zu bytes: %.2f ms (%.0f 次系统调用)\n",
           file_size, time_per_byte, (double)file_size);

    // 方式2: 4KB 块读取
    char buffer[4096];
    start = clock();
    lseek(fd, 0, SEEK_SET);
    ssize_t n;
    size_t total_reads = 0;
    while ((n = read(fd, buffer, sizeof(buffer))) > 0) {
        total_reads++;
    }
    end = clock();
    double time_batch = ((double)(end - start)) / CLOCKS_PER_SEC * 1000;
    printf("4KB 块读取 %zu bytes: %.2f ms (%zu 次系统调用)\n",
           file_size, time_batch, total_reads);

    // 方式3: 一次性 mmap (零系统调用读)
    start = clock();
    void *mapped = mmap(NULL, file_size, PROT_READ, MAP_PRIVATE, fd, 0);
    // 直接访问 mapped 内存，无需 read() 系统调用
    volatile char dummy = ((char*)mapped)[file_size - 1];  // 触发页加载
    end = clock();
    double time_mmap = ((double)(end - start)) / CLOCKS_PER_SEC * 1000;
    printf("mmap 访问 %zu bytes: %.2f ms (1 次 mmap 调用，之后零系统调用)\n",
           file_size, time_mmap);

    munmap(mapped, file_size);
    close(fd);

    printf("\n批处理优化效果: %.0fx 提升\n", time_per_byte / time_batch);
    printf("mmap 优化效果: %.0fx 提升\n", time_per_byte / time_mmap);
}

// ============================================
// 性能对比：内核 Bypass 带来的提升
// ============================================
void show_performance_comparison(void) {
    printf("\n--- 性能对比总结 ---\n");
    printf("┌──────────────────┬────────────┬────────────┬──────────────┐\n");
    printf("│     技术          │  延迟      │ 吞吐量     │ CPU使用率    │\n");
    printf("├──────────────────┼────────────┼────────────┼──────────────┤\n");
    printf("│ 传统 read/write  │ ~5-10μs    │ ~1GB/s     │ 高 (多次拷贝)│\n");
    printf("│ sendfile         │ ~3-5μs     │ ~3GB/s     │ 中 (内核拷贝)│\n");
    printf("│ splice           │ ~2-4μs     │ ~5GB/s     │ 低 (零拷贝)  │\n");
    printf("│ io_uring         │ ~1-2μs     │ ~10GB/s    │ 低 (批量处理)│\n");
    printf("│ AF_XDP           │ <1μs       │ ~20GB/s    │ 极低 (Bypass)│\n");
    printf("│ DPDK             │ ~0.5μs     │ ~100GB/s   │ 极低 (专用)  │\n");
    printf("└──────────────────┴────────────┴────────────┴──────────────┘\n\n");

    printf("适用场景:\n");
    printf("  - sendfile/splice: 静态文件服务器 (Nginx/Apache)\n");
    printf("  - io_uring:        高并发数据库 (MySQL, PostgreSQL)\n");
    printf("  - AF_XDP:          高频交易, DDoS 防护\n");
    printf("  - DPDK:            电信级路由器, 5G核心网\n");
}

// ============================================
// 主函数
// ============================================
int main(int argc, char *argv[]) {
    const char *test_file = "/tmp/kernel_bypass_test.dat";

    printf("========================================\n");
    printf("    内核 Bypass (Kernel Bypass) Demo     \n");
    printf("========================================\n");

    // 创建测试文件
    int fd = open(test_file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        // 写入 10MB 测试数据
        char *data = malloc(1024 * 1024);
        memset(data, 0x42, 1024 * 1024);
        for (int i = 0; i < 10; i++) {
            write(fd, data, 1024 * 1024);
        }
        free(data);
        close(fd);
    }

    // 演示1: io_uring
    io_uring_demo(test_file);

    // 演示2: AF_XDP 概念
    af_xdp_demo();

    // 演示3: 批处理优化
    batched_io_demo(test_file);

    // 性能对比
    show_performance_comparison();

    // 清理
    unlink(test_file);

    return 0;
}

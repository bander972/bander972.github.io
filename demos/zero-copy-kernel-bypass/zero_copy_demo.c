/**
 * ============================================
 * 零拷贝 (Zero-Copy) 技术 Demo
 * ============================================
 * 
 * 零拷贝的核心思想：避免数据在用户态和内核态之间多次拷贝，
 * 减少 CPU 开销和内存带宽占用。
 * 
 * 本 Demo 展示三种零拷贝方式：
 * 1. mmap() + write()  - 内存映射方式
 * 2. sendfile()        - 内核态直接转发
 * 3. splice()          - 管道零拷贝
 * 
 * 编译: gcc -o zero_copy_demo zero_copy_demo.c
 * 运行: ./zero_copy_demo <源文件> <目标文件>
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sendfile.h>
#include <errno.h>
#include <time.h>

#define BUFFER_SIZE 4096

// ============================================
// 传统拷贝方式 (4次拷贝, 4次上下文切换)
// read() + write()
// [磁盘] -> [内核页缓存] -> [用户态buffer] -> [内核socket buffer] -> [网卡/NIC]
// ============================================
void traditional_copy(const char *src, const char *dst, size_t file_size) {
    int src_fd = open(src, O_RDONLY);
    int dst_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    
    if (src_fd < 0 || dst_fd < 0) {
        perror("open");
        return;
    }
    
    char *buffer = (char *)malloc(BUFFER_SIZE);
    ssize_t bytes_read, bytes_written;
    size_t total = 0;
    
    clock_t start = clock();
    
    while ((bytes_read = read(src_fd, buffer, BUFFER_SIZE)) > 0) {
        char *ptr = buffer;
        while (bytes_read > 0) {
            bytes_written = write(dst_fd, ptr, bytes_read);
            if (bytes_written < 0) {
                perror("write");
                break;
            }
            bytes_read -= bytes_written;
            ptr += bytes_written;
            total += bytes_written;
        }
    }
    
    clock_t end = clock();
    double time_spent = ((double)(end - start)) / CLOCKS_PER_SEC * 1000;
    
    printf("[传统拷贝] 完成: %zu bytes, 耗时: %.2f ms\n", total, time_spent);
    printf("  数据流: 磁盘 -> 内核页缓存 -> 用户态buffer -> 内核buffer -> 目标\n");
    printf("  拷贝次数: 4次 (DMA拷贝 + CPU拷贝 + CPU拷贝 + DMA拷贝)\n\n");
    
    free(buffer);
    close(src_fd);
    close(dst_fd);
}

// ============================================
// 零拷贝方式1: mmap() + write()
// 将文件映射到内存，直接操作内存
// [磁盘] -> [内核页缓存] -> [内核socket buffer] -> [网卡]
// 减少一次用户态到内核态的拷贝
// ============================================
void mmap_copy(const char *src, const char *dst, size_t file_size) {
    int src_fd = open(src, O_RDONLY);
    int dst_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    
    if (src_fd < 0 || dst_fd < 0) {
        perror("open");
        return;
    }
    
    // 扩展目标文件大小
    if (ftruncate(dst_fd, file_size) < 0) {
        perror("ftruncate");
        return;
    }
    
    clock_t start = clock();
    
    // 将源文件映射到内存
    void *src_map = mmap(NULL, file_size, PROT_READ, MAP_PRIVATE, src_fd, 0);
    if (src_map == MAP_FAILED) {
        perror("mmap");
        return;
    }
    
    // 将内存中的数据写入目标文件
    ssize_t written = write(dst_fd, src_map, file_size);
    
    clock_t end = clock();
    double time_spent = ((double)(end - start)) / CLOCKS_PER_SEC * 1000;
    
    printf("[mmap 零拷贝] 完成: %zd bytes, 耗时: %.2f ms\n", written, time_spent);
    printf("  数据流: 磁盘 -> 内核页缓存(共享) -> 内核buffer -> 目标\n");
    printf("  拷贝次数: 3次 (减少一次用户态拷贝)\n\n");
    
    munmap(src_map, file_size);
    close(src_fd);
    close(dst_fd);
}

// ============================================
// 零拷贝方式2: sendfile()
// 内核态直接在内核缓冲区之间拷贝数据
// [磁盘] -> [内核页缓存] -> [内核socket buffer] -> [网卡]
// 数据完全不经过用户态
// ============================================
void sendfile_copy(const char *src, const char *dst, size_t file_size) {
    int src_fd = open(src, O_RDONLY);
    int dst_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    
    if (src_fd < 0 || dst_fd < 0) {
        perror("open");
        return;
    }
    
    clock_t start = clock();
    
    off_t offset = 0;
    ssize_t sent;
    size_t total = 0;
    
    // sendfile 在内核态完成数据拷贝
    while (total < file_size) {
        sent = sendfile(dst_fd, src_fd, &offset, file_size - total);
        if (sent < 0) {
            perror("sendfile");
            break;
        }
        total += sent;
    }
    
    clock_t end = clock();
    double time_spent = ((double)(end - start)) / CLOCKS_PER_SEC * 1000;
    
    printf("[sendfile 零拷贝] 完成: %zu bytes, 耗时: %.2f ms\n", total, time_spent);
    printf("  数据流: 磁盘 -> 内核页缓存 -> 目标 (完全在内核态)\n");
    printf("  拷贝次数: 2次 (DMA拷贝 + DMA拷贝)\n\n");
    
    close(src_fd);
    close(dst_fd);
}

// ============================================
// 零拷贝方式3: splice()
// 在两个文件描述符之间移动数据，使用管道作为中介
// 要求其中一个必须是管道
// 完全在内核态完成，甚至不需要CPU拷贝
// ============================================
void splice_copy(const char *src, const char *dst, size_t file_size) {
    int src_fd = open(src, O_RDONLY);
    int dst_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    
    if (src_fd < 0 || dst_fd < 0) {
        perror("open");
        return;
    }
    
    // 创建管道
    int pipefd[2];
    if (pipe(pipefd) < 0) {
        perror("pipe");
        return;
    }
    
    clock_t start = clock();
    
    size_t total = 0;
    while (total < file_size) {
        // 从文件 splice 到管道
        ssize_t bytes_in_pipe = splice(src_fd, NULL, pipefd[1], NULL, 
                                       file_size - total, SPLICE_F_MOVE | SPLICE_F_MORE);
        if (bytes_in_pipe < 0) {
            perror("splice (to pipe)");
            break;
        }
        if (bytes_in_pipe == 0) break;
        
        // 从管道 splice 到目标文件
        ssize_t bytes_written = splice(pipefd[0], NULL, dst_fd, NULL, 
                                       bytes_in_pipe, SPLICE_F_MOVE | SPLICE_F_MORE);
        if (bytes_written < 0) {
            perror("splice (from pipe)");
            break;
        }
        
        total += bytes_written;
    }
    
    clock_t end = clock();
    double time_spent = ((double)(end - start)) / CLOCKS_PER_SEC * 1000;
    
    printf("[splice 零拷贝] 完成: %zu bytes, 耗时: %.2f ms\n", total, time_spent);
    printf("  数据流: 文件 -> 管道 -> 文件 (完全在内核态，零CPU拷贝)\n");
    printf("  拷贝次数: 0次CPU拷贝 (纯内核态数据移动)\n\n");
    
    close(pipefd[0]);
    close(pipefd[1]);
    close(src_fd);
    close(dst_fd);
}

// ============================================
// 生成测试文件
// ============================================
void generate_test_file(const char *filename, size_t size_mb) {
    int fd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        perror("open");
        return;
    }
    
    // 使用fallocate快速分配空间（如果支持）
    if (fallocate(fd, 0, 0, size_mb * 1024 * 1024) < 0) {
        // 回退到手动写入
        char *buffer = (char *)malloc(BUFFER_SIZE);
        memset(buffer, 'A', BUFFER_SIZE);
        for (size_t i = 0; i < (size_mb * 1024 * 1024) / BUFFER_SIZE; i++) {
            write(fd, buffer, BUFFER_SIZE);
        }
        free(buffer);
    }
    
    close(fd);
    printf("已生成测试文件: %s (大小: %zu MB)\n\n", filename, size_mb);
}

// ============================================
// 主函数
// ============================================
int main(int argc, char *argv[]) {
    const char *test_file = "/tmp/zero_copy_test.dat";
    const char *dst_file = "/tmp/zero_copy_dst.dat";
    size_t test_size_mb = 100;  // 测试文件大小 100MB
    
    printf("========================================\n");
    printf("       零拷贝 (Zero-Copy) 技术 Demo       \n");
    printf("========================================\n\n");
    
    // 生成测试文件
    generate_test_file(test_file, test_size_mb);
    
    struct stat st;
    if (stat(test_file, &st) < 0) {
        perror("stat");
        return 1;
    }
    size_t file_size = st.st_size;
    
    printf("开始测试不同拷贝方式...\n\n");
    
    // 1. 传统拷贝
    traditional_copy(test_file, dst_file, file_size);
    unlink(dst_file);
    
    // 2. mmap 零拷贝
    mmap_copy(test_file, dst_file, file_size);
    unlink(dst_file);
    
    // 3. sendfile 零拷贝
    sendfile_copy(test_file, dst_file, file_size);
    unlink(dst_file);
    
    // 4. splice 零拷贝
    splice_copy(test_file, dst_file, file_size);
    unlink(dst_file);
    
    // 清理
    unlink(test_file);
    
    printf("========================================\n");
    printf("总结:\n");
    printf("  传统方式: 4次拷贝, 4次上下文切换\n");
    printf("  mmap:     3次拷贝, 减少用户态buffer\n");
    printf("  sendfile: 2次拷贝, 数据不经过用户态\n");
    printf("  splice:   0次CPU拷贝, 纯内核态移动\n");
    printf("========================================\n");
    
    return 0;
}

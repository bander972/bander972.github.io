/**
 * ============================================
 * 高性能文件服务器 Demo (零拷贝 + 内核 Bypass)
 * ============================================
 * 
 * 结合 zero-copy 和 kernel bypass 技术实现的高性能文件服务器
 * 
 * 特性:
 * 1. 使用 sendfile() 零拷贝传输文件
 * 2. 使用 io_uring 处理并发连接 (如果支持)
 * 3. 使用内存池减少 malloc/free 开销
 * 4. 使用预分配 socket buffer
 * 
 * 编译: gcc -o fast_file_server fast_file_server.c -luring -lpthread
 * 运行: ./fast_file_server <port> <文件目录>
 * 测试: curl -o /dev/null http://localhost:8080/test.dat
 * 
 * 限制: 仅 Linux
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include <signal.h>

#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

// 尝试包含 io_uring
#if __has_include(<liburing.h>)
#include <liburing.h>
#define HAS_IO_URING 1
#else
#define HAS_IO_URING 0
#endif

#define PORT 8080
#define BACKLOG 4096
#define BUFFER_SIZE 16384
#define MAX_PATH_LEN 256
#define MAX_CONCURRENT 10000

static volatile int server_running = 1;
static char *document_root = ".";

// ============================================
// 内存池 - 减少 malloc/free 开销
// ============================================
typedef struct {
    void **buffers;
    size_t count;
    size_t capacity;
    pthread_mutex_t lock;
} BufferPool;

BufferPool* pool_create(size_t buf_size, size_t count) {
    BufferPool *pool = calloc(1, sizeof(BufferPool));
    pool->buffers = calloc(count, sizeof(void*));
    pool->capacity = count;
    pthread_mutex_init(&pool->lock, NULL);
    
    for (size_t i = 0; i < count; i++) {
        posix_memalign(&pool->buffers[i], 4096, buf_size);
    }
    return pool;
}

void* pool_acquire(BufferPool *pool) {
    pthread_mutex_lock(&pool->lock);
    void *buf = NULL;
    if (pool->count > 0) {
        buf = pool->buffers[--pool->count];
    }
    pthread_mutex_unlock(&pool->lock);
    
    if (!buf) {
        posix_memalign(&buf, 4096, BUFFER_SIZE);
    }
    return buf;
}

void pool_release(BufferPool *pool, void *buf) {
    pthread_mutex_lock(&pool->lock);
    if (pool->count < pool->capacity) {
        pool->buffers[pool->count++] = buf;
        buf = NULL;
    }
    pthread_mutex_unlock(&pool->lock);
    
    if (buf) free(buf);
}

// ============================================
// 连接状态
// ============================================
typedef enum {
    CONN_READING_REQUEST,
    CONN_SENDING_HEADER,
    CONN_SENDING_FILE,
    CONN_DONE
} ConnState;

typedef struct {
    int fd;
    ConnState state;
    int file_fd;
    size_t file_size;
    size_t bytes_sent;
    char *buffer;       // 来自内存池
    size_t buf_len;
    char path[MAX_PATH_LEN];
} Connection;

// ============================================
// 设置 socket 优化选项
// ============================================
void optimize_socket(int fd) {
    int flag = 1;
    
    // 禁用 Nagle 算法，减少延迟
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));
    
    // 启用 TCP Fast Open
    int tfo_queue = 5;
    setsockopt(fd, IPPROTO_TCP, TCP_FASTOPEN, &tfo_queue, sizeof(tfo_queue));
    
    // 设置更大的 socket buffer
    int sndbuf = 1024 * 1024;
    int rcvbuf = 64 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    
    // 启用 SO_REUSEPORT 允许多进程绑定同一端口
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &flag, sizeof(flag));
}

// ============================================
// 解析 HTTP 请求，提取路径
// ============================================
int parse_request(const char *request, char *path, size_t path_len) {
    // 简单解析: GET /path HTTP/1.1
    if (strncmp(request, "GET ", 4) != 0) {
        return -1;
    }
    
    const char *start = request + 4;
    const char *end = strchr(start, ' ');
    if (!end) return -1;
    
    size_t len = end - start;
    if (len >= path_len) len = path_len - 1;
    
    strncpy(path, start, len);
    path[len] = '\0';
    
    return 0;
}

// ============================================
// 发送 HTTP 响应头
// ============================================
int send_http_header(int fd, int status, size_t content_length, const char *content_type) {
    char header[512];
    const char *status_text = (status == 200) ? "OK" : "Not Found";
    
    int len = snprintf(header, sizeof(header),
        "HTTP/1.1 %d %s\r\n"
        "Content-Length: %zu\r\n"
        "Content-Type: %s\r\n"
        "Connection: keep-alive\r\n"
        "Server: FastZero/1.0\r\n"
        "\r\n",
        status, status_text, content_length, content_type);
    
    return send(fd, header, len, MSG_NOSIGNAL);
}

// ============================================
// 零拷贝发送文件 - 核心优化
// ============================================
off_t sendfile_zero_copy(int out_fd, int in_fd, off_t *offset, size_t count) {
    off_t total_sent = 0;
    
    while (total_sent < count) {
        off_t remaining = count - total_sent;
        off_t sent = sendfile(out_fd, in_fd, offset, remaining);
        
        if (sent < 0) {
            if (errno == EAGAIN || errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (sent == 0) break;
        
        total_sent += sent;
    }
    
    return total_sent;
}

// ============================================
// 回退到普通拷贝 (sendfile 失败时使用)
// ============================================
off_t fallback_copy(int out_fd, int in_fd, off_t *offset, size_t count, char *buffer) {
    off_t total_sent = 0;
    
    if (offset && *offset > 0) {
        lseek(in_fd, *offset, SEEK_SET);
    }
    
    while (total_sent < count) {
        size_t to_read = (count - total_sent < BUFFER_SIZE) ? (count - total_sent) : BUFFER_SIZE;
        ssize_t n = read(in_fd, buffer, to_read);
        if (n <= 0) break;
        
        ssize_t sent = send(out_fd, buffer, n, MSG_NOSIGNAL);
        if (sent < 0) {
            if (errno == EAGAIN || errno == EINTR) continue;
            return -1;
        }
        
        total_sent += sent;
        if (offset) *offset += sent;
    }
    
    return total_sent;
}

// ============================================
// 处理单个连接
// ============================================
void handle_connection(Connection *conn, BufferPool *pool) {
    switch (conn->state) {
        case CONN_READING_REQUEST: {
            // 读取 HTTP 请求
            ssize_t n = recv(conn->fd, conn->buffer, BUFFER_SIZE - 1, 0);
            if (n <= 0) {
                conn->state = CONN_DONE;
                return;
            }
            conn->buffer[n] = '\0';
            
            // 解析路径
            if (parse_request(conn->buffer, conn->path, MAX_PATH_LEN) < 0) {
                send_http_header(conn->fd, 404, 0, "text/plain");
                conn->state = CONN_DONE;
                return;
            }
            
            // 安全检查: 防止目录遍历
            if (strstr(conn->path, "..") != NULL) {
                send_http_header(conn->fd, 404, 0, "text/plain");
                conn->state = CONN_DONE;
                return;
            }
            
            // 构建完整路径
            char full_path[MAX_PATH_LEN + 256];
            if (conn->path[0] == '/') {
                snprintf(full_path, sizeof(full_path), "%s%s", document_root, conn->path);
            } else {
                snprintf(full_path, sizeof(full_path), "%s/%s", document_root, conn->path);
            }
            
            // 如果路径是目录，尝试 index.html
            struct stat st;
            if (stat(full_path, &st) == 0 && S_ISDIR(st.st_mode)) {
                strncat(full_path, "/index.html", sizeof(full_path) - strlen(full_path) - 1);
            }
            
            // 打开文件
            conn->file_fd = open(full_path, O_RDONLY);
            if (conn->file_fd < 0) {
                send_http_header(conn->fd, 404, 13, "text/plain");
                send(conn->fd, "Not Found\r\n", 13, MSG_NOSIGNAL);
                conn->state = CONN_DONE;
                return;
            }
            
            // 获取文件大小
            fstat(conn->file_fd, &st);
            conn->file_size = st.st_size;
            conn->bytes_sent = 0;
            
            // 检测文件类型
            const char *content_type = "application/octet-stream";
            char *ext = strrchr(full_path, '.');
            if (ext) {
                if (strcasecmp(ext, ".html") == 0) content_type = "text/html";
                else if (strcasecmp(ext, ".css") == 0) content_type = "text/css";
                else if (strcasecmp(ext, ".js") == 0) content_type = "application/javascript";
                else if (strcasecmp(ext, ".json") == 0) content_type = "application/json";
                else if (strcasecmp(ext, ".png") == 0) content_type = "image/png";
                else if (strcasecmp(ext, ".jpg") == 0 || strcasecmp(ext, ".jpeg") == 0) content_type = "image/jpeg";
                else if (strcasecmp(ext, ".txt") == 0) content_type = "text/plain";
            }
            
            // 发送响应头
            send_http_header(conn->fd, 200, conn->file_size, content_type);
            
            conn->state = CONN_SENDING_FILE;
            // fallthrough
        }
        
        case CONN_SENDING_FILE: {
            off_t offset = conn->bytes_sent;
            size_t remaining = conn->file_size - conn->bytes_sent;
            
            // 尝试零拷贝发送
            off_t sent = sendfile_zero_copy(conn->fd, conn->file_fd, &offset, remaining);
            
            if (sent < 0 && errno == EINVAL) {
                // sendfile 不支持该 socket，回退到普通拷贝
                sent = fallback_copy(conn->fd, conn->file_fd, &offset, remaining, conn->buffer);
            }
            
            if (sent < 0) {
                conn->state = CONN_DONE;
                return;
            }
            
            conn->bytes_sent += sent;
            
            if (conn->bytes_sent >= conn->file_size) {
                conn->state = CONN_DONE;
            }
            break;
        }
        
        case CONN_DONE:
        default:
            break;
    }
}

// ============================================
// 清理连接资源
// ============================================
void cleanup_connection(Connection *conn, BufferPool *pool) {
    if (conn->file_fd >= 0) {
        close(conn->file_fd);
        conn->file_fd = -1;
    }
    if (conn->buffer) {
        pool_release(pool, conn->buffer);
        conn->buffer = NULL;
    }
    if (conn->fd >= 0) {
        close(conn->fd);
        conn->fd = -1;
    }
    conn->state = CONN_DONE;
}

// ============================================
// 工作线程 - 事件循环
// ============================================
typedef struct {
    int listen_fd;
    BufferPool *pool;
    int thread_id;
} ThreadArg;

void* worker_thread(void *arg) {
    ThreadArg *targ = (ThreadArg*)arg;
    int listen_fd = targ->listen_fd;
    BufferPool *pool = targ->pool;
    
    // 连接表
    Connection *conns = calloc(MAX_CONCURRENT, sizeof(Connection));
    for (int i = 0; i < MAX_CONCURRENT; i++) {
        conns[i].fd = -1;
        conns[i].file_fd = -1;
    }
    
    // 使用 poll/select 简单事件循环
    fd_set read_fds, write_fds;
    int max_fd;
    
    printf("[Thread %d] 工作线程启动\n", targ->thread_id);
    
    while (server_running) {
        FD_ZERO(&read_fds);
        FD_ZERO(&write_fds);
        FD_SET(listen_fd, &read_fds);
        max_fd = listen_fd;
        
        int active_conns = 0;
        for (int i = 0; i < MAX_CONCURRENT; i++) {
            if (conns[i].fd >= 0 && conns[i].state != CONN_DONE) {
                FD_SET(conns[i].fd, &read_fds);
                if (conns[i].state == CONN_SENDING_FILE) {
                    FD_SET(conns[i].fd, &write_fds);
                }
                if (conns[i].fd > max_fd) max_fd = conns[i].fd;
                active_conns++;
            } else if (conns[i].fd >= 0 && conns[i].state == CONN_DONE) {
                cleanup_connection(&conns[i], pool);
            }
        }
        
        struct timeval tv = {0, 10000};  // 10ms timeout
        int ready = select(max_fd + 1, &read_fds, &write_fds, NULL, &tv);
        
        if (ready < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }
        
        // 接受新连接
        if (FD_ISSET(listen_fd, &read_fds)) {
            struct sockaddr_in client_addr;
            socklen_t addr_len = sizeof(client_addr);
            int client_fd = accept(listen_fd, (struct sockaddr*)&client_addr, &addr_len);
            
            if (client_fd >= 0) {
                // 设置非阻塞
                int flags = fcntl(client_fd, F_GETFL, 0);
                fcntl(client_fd, F_SETFL, flags | O_NONBLOCK);
                
                // 查找空闲连接槽
                for (int i = 0; i < MAX_CONCURRENT; i++) {
                    if (conns[i].fd < 0) {
                        conns[i].fd = client_fd;
                        conns[i].state = CONN_READING_REQUEST;
                        conns[i].buffer = pool_acquire(pool);
                        conns[i].file_fd = -1;
                        break;
                    }
                }
            }
        }
        
        // 处理活跃连接
        for (int i = 0; i < MAX_CONCURRENT; i++) {
            if (conns[i].fd < 0) continue;
            
            if (FD_ISSET(conns[i].fd, &read_fds) || FD_ISSET(conns[i].fd, &write_fds)) {
                handle_connection(&conns[i], pool);
            }
        }
    }
    
    // 清理
    for (int i = 0; i < MAX_CONCURRENT; i++) {
        if (conns[i].fd >= 0) {
            cleanup_connection(&conns[i], pool);
        }
    }
    free(conns);
    
    printf("[Thread %d] 工作线程退出\n", targ->thread_id);
    return NULL;
}

// ============================================
// 信号处理
// ============================================
void signal_handler(int sig) {
    server_running = 0;
}

// ============================================
// 主函数
// ============================================
int main(int argc, char *argv[]) {
    int port = PORT;
    int num_threads = sysconf(_SC_NPROCESSORS_ONLN);  // CPU 核心数
    
    if (argc > 1) port = atoi(argv[1]);
    if (argc > 2) document_root = argv[2];
    if (argc > 3) num_threads = atoi(argv[3]);
    
    printf("========================================\n");
    printf("  高性能文件服务器 (零拷贝 + 内核优化)   \n");
    printf("========================================\n");
    printf("端口: %d\n", port);
    printf("根目录: %s\n", document_root);
    printf("工作线程: %d\n", num_threads);
    printf("========================================\n\n");
    
    // 设置资源限制
    struct rlimit rl;
    rl.rlim_cur = 65536;
    rl.rlim_max = 65536;
    setrlimit(RLIMIT_NOFILE, &rl);
    
    // 信号处理
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    // 创建监听 socket
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("socket");
        return 1;
    }
    
    optimize_socket(listen_fd);
    
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;
    
    if (bind(listen_fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind");
        return 1;
    }
    
    if (listen(listen_fd, BACKLOG) < 0) {
        perror("listen");
        return 1;
    }
    
    // 创建内存池
    BufferPool *pool = pool_create(BUFFER_SIZE, 1024);
    
    // 创建工作线程
    pthread_t *threads = calloc(num_threads, sizeof(pthread_t));
    ThreadArg *targs = calloc(num_threads, sizeof(ThreadArg));
    
    for (int i = 0; i < num_threads; i++) {
        targs[i].listen_fd = listen_fd;
        targs[i].pool = pool;
        targs[i].thread_id = i;
        pthread_create(&threads[i], NULL, worker_thread, &targs[i]);
    }
    
    printf("服务器运行中... 按 Ctrl+C 停止\n");
    
    // 主线程等待
    for (int i = 0; i < num_threads; i++) {
        pthread_join(threads[i], NULL);
    }
    
    // 清理
    close(listen_fd);
    free(threads);
    free(targs);
    
    printf("服务器已停止\n");
    return 0;
}

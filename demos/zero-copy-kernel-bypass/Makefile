# ============================================
# Makefile for Zero-Copy & Kernel Bypass Demos
# ============================================

CC = gcc
CFLAGS = -O2 -Wall -D_GNU_SOURCE
LDFLAGS = -lpthread

# 检查是否支持 io_uring
HAS_IO_URING := $(shell pkg-config --exists liburing 2>/dev/null && echo 1 || echo 0)

ifeq ($(HAS_IO_URING),1)
    CFLAGS += -DHAS_IO_URING=1
    LDFLAGS += -luring
endif

TARGETS = zero_copy_demo kernel_bypass_demo fast_file_server

all: $(TARGETS)

zero_copy_demo: zero_copy_demo.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

kernel_bypass_demo: kernel_bypass_demo.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

fast_file_server: fast_file_server.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f $(TARGETS)

# 运行测试
run-zero-copy: zero_copy_demo
	./zero_copy_demo

run-kernel-bypass: kernel_bypass_demo
	./kernel_bypass_demo

# 快速文件服务器测试
run-server: fast_file_server
	./fast_file_server 8080 . 4

test-server:
	@echo "测试文件服务器..."
	@dd if=/dev/zero of=/tmp/test_100m.dat bs=1M count=100 2>/dev/null
	@echo "传统下载 (curl):"
	@time curl -o /dev/null -s http://localhost:8080/tmp/test_100m.dat
	@rm -f /tmp/test_100m.dat

.PHONY: all clean run-zero-copy run-kernel-bypass run-server test-server

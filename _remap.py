#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""Remap all post front-matter categories+tags to topic-based taxonomy."""
import re, glob, os

# filename -> ([categories], [tags])
M = {
"00-索引与来源.md": (["工程方法论","索引"], ["索引","会话归档"]),
"01-RDMA-ZeroCopy-KernelBypass-基础.md": (["高性能网络","零拷贝与内核旁路"], ["RDMA","零拷贝","内核旁路"]),
"01-UMDK-URMA协议栈.md": (["高性能网络","RDMA/URMA"], ["RDMA","UMDK","URMA"]),
"01-URMA核心概念与建链.md": (["高性能网络","RDMA/URMA"], ["RDMA","URMA","建链"]),
"01-chat模式问答精要.md": (["工程方法论","AI 协作"], ["AI协作","chat模式"]),
"01-问题排查手册.md": (["系统与内核","调试与取证"], ["排错","速查"]),
"02-URMA-UBCORE-内核机制与排错.md": (["高性能网络","RDMA/URMA"], ["RDMA","URMA","内核","排错"]),
"02-URMA数据面与性能优化.md": (["高性能网络","RDMA/URMA"], ["RDMA","数据面","性能优化"]),
"02-rpc-urma-demo.md": (["高性能网络","RPC 与 FBThrift"], ["RDMA","RPC","性能测试"]),
"02-work模式工程实践.md": (["工程方法论","AI 协作"], ["AI协作","work模式"]),
"02-硬约束与教训清单.md": (["工程方法论","开发工作流"], ["工程实践","教训"]),
"03-C++构建与工程化.md": (["编译与工具链","构建与排错"], ["C++","构建系统"]),
"03-URMA接口调研与fbthrift适配方案.md": (["高性能网络","RPC 与 FBThrift"], ["RDMA","RPC","FBThrift"]),
"03-URMA连接管理Demo.md": (["高性能网络","RDMA/URMA"], ["RDMA","URMA","Demo"]),
"03-专题-URMA×FBThrift适配与性能工程.md": (["高性能网络","RPC 与 FBThrift"], ["RDMA","RPC","FBThrift","性能优化"]),
"03-开发工作流与Git.md": (["工程方法论","开发工作流"], ["Git","工作流"]),
"04-ubs-mem内存服务.md": (["高性能网络","RDMA/URMA"], ["RDMA","内存服务"]),
"04-专题-URMA内核排障与perftest多进程压测.md": (["高性能网络","RDMA/URMA"], ["RDMA","性能测试","排错"]),
"04-性能测试与度量.md": (["性能优化","度量方法"], ["性能测试","度量"]),
"04-编程思想与工程方法论.md": (["工程方法论","开发工作流"], ["方法论","编程思想"]),
"04-高性能RPC性能优化方法论.md": (["高性能网络","RPC 与 FBThrift"], ["RPC","性能优化","方法论"]),
"05-PyTorch-KDNN算子适配.md": (["AI 框架","算子适配"], ["PyTorch","KDNN","算子"]),
"05-PyTorch编译与自定义算子.md": (["AI 框架","PyTorch"], ["PyTorch","自定义算子","编译"]),
"05-URMA-fbthrift项目实战经验.md": (["高性能网络","RPC 与 FBThrift"], ["RDMA","RPC","FBThrift","实战"]),
"05-专题-难抵极算法与可视化.md": (["算法","几何与可视化"], ["算法","可视化","Python"]),
"05-构建与链接排错.md": (["编译与工具链","构建与排错"], ["C++","CMake","链接"]),
"06-LD_PRELOAD与零拷贝实验.md": (["系统与内核","动态装载与链接"], ["LD_PRELOAD","零拷贝","Linux"]),
"06-URMA-perftest多进程压测.md": (["高性能网络","RDMA/URMA"], ["RDMA","性能测试","压测"]),
"06-系统级网络与零拷贝.md": (["高性能网络","零拷贝与内核旁路"], ["零拷贝","内核旁路","Linux"]),
"06-经验-AI协作工程纪律.md": (["工程方法论","AI 协作"], ["AI协作","工程纪律"]),
"06-诊断推理与证据链.md": (["工程方法论","开发工作流"], ["诊断","证据链","方法论"]),
"07-C与C++语言基础问答精要.md": (["编译与工具链","C/C++ 语言"], ["C++","语言基础"]),
"07-MPI-UCX-UMDK环境搭建.md": (["高性能网络","环境搭建"], ["MPI","UCX","UMDK"]),
"07-构建安全加固与工具链.md": (["编译与工具链","工具链安全"], ["构建安全","工具链"]),
"08-小项目与算法.md": (["算法","算法题"], ["算法","小项目"]),
"08-性能度量与算力判据.md": (["性能优化","度量方法"], ["性能测试","算力"]),
"08-构建工具链与编译排错.md": (["编译与工具链","构建与排错"], ["C++","工具链","编译排错"]),
"09-PyTorch源码与算子.md": (["AI 框架","PyTorch"], ["PyTorch","源码","算子"]),
"09-动态装载与符号解析.md": (["系统与内核","动态装载与链接"], ["dlopen","dlsym","LD_PRELOAD"]),
"09-工具与环境经验.md": (["系统与内核","Linux 运维"], ["Linux","工具","环境"]),
"10-ARM-SIMD与GEMM优化.md": (["性能优化","ARM SIMD"], ["ARM","NEON","GEMM"]),
"10-多进程应用调试与信号取证.md": (["系统与内核","调试与取证"], ["GDB","调试","ARM"]),
"11-Linux系统与网络运维命令.md": (["系统与内核","Linux 运维"], ["Linux","运维","网络"]),
"12-算法题与体系结构学习资料.md": (["算法","算法题"], ["算法","体系结构"]),
"README.md": (["工程方法论","索引"], ["索引"]),
"chat_list_overview.md": (["工程方法论","索引"], ["索引","会话列表"]),
"css-learning-notes-1.md": (["前端","CSS"], ["CSS","基础"]),
"introduction-to-html.md": (["前端","HTML"], ["HTML","基础"]),
}

def build_block(cats, tags):
    lines = ["categories:"]
    for c in cats:
        lines.append("  - " + c)
    lines.append("tags:")
    for t in tags:
        lines.append("  - " + t)
    return "\n".join(lines)

changed = 0
for fn, (cats, tags) in M.items():
    if not os.path.exists(fn):
        print("MISS:", fn); continue
    with open(fn, encoding="utf-8") as f:
        txt = f.read()
    # match front matter
    m = re.match(r"^(---\n)(.*?)(\n---)", txt, re.S)
    if not m:
        print("NO-FM:", fn); continue
    fm = m.group(2)
    # build new cat+tag block
    new_block = build_block(cats, tags)
    # replace categories:... through end of tags list
    # pattern: categories:\n((  - .*\n)+)tags:\n((  - .*\n)*)
    pat = re.compile(r"categories:\n(?:  - .*\n)+tags:\n(?:  - .*\n)*", re.M)
    if pat.search(fm):
        new_fm = pat.sub(new_block + "\n", fm)
    else:
        # append before closing
        new_fm = fm.rstrip("\n") + "\n" + new_block + "\n"
    new_txt = txt[:m.start(2)] + new_fm + txt[m.end(2):]
    if new_txt != txt:
        with open(fn, "w", encoding="utf-8") as f:
            f.write(new_txt)
        changed += 1
        print("OK:", fn)
    else:
        print("SAME:", fn)

print(f"\nTotal changed: {changed}")

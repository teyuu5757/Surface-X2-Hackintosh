// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#pragma once
#include "darwin_syscalls.h"

enum { report_fd = 9, success_exit = 42, record_magic = 0x334d5253 };

struct probe_record {
    uint32_t tag;
    int pid, parent;
    uint32_t cpus, pagesize;
};

static inline uint32_t hardware(int key)
{
    int mib[2] = {CTL_HW, key};
    uint32_t value = 0;
    size_t len = sizeof(value);
    if (sys_sysctl(mib, 2, &value, &len) != 0 || len != sizeof(value)) {
        return 0;
    }
    return value;
}

// The initial Darwin stack need not be aligned for a call into C.
#define START(entry) __asm__( \
    ".text\n.globl _start\n.p2align 2\n_start:\n" \
    "mov x9, sp\nand x9, x9, #-16\nmov sp, x9\n" \
    "mov x29, #0\nmov x30, #0\nbl _" #entry "\nbrk #1\n")

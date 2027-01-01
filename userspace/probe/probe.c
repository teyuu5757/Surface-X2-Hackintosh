// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "common.h"

// Touch the same two file pages that XNU reads via vn_rdwr at offset 4092.
// Volatile loads make the child verify its mapping instead of a folded constant.
__attribute__((section("__TEXT,__probe"), used, aligned(2048)))
static const unsigned char pattern[4096] = {
    [0 ... 2047] = 0x5a, [2048 ... 4095] = 0xa5
};

__attribute__((used, noreturn)) static void probe(void)
{
    const volatile unsigned char *bytes = pattern;
    for (size_t i = 0; i < sizeof(pattern); i++) {
        if (bytes[i] != (i < 2048 ? 0x5a : 0xa5)) sys_exit(120);
    }
    const struct probe_record reply = {
        record_magic, sys_getpid(), sys_getppid(), hardware(HW_NCPU), hardware(HW_PAGESIZE)
    };
    if (reply.pid <= 1 || reply.parent != 1) {
        sys_exit(121);
    }
    if (sys_write(report_fd, &reply, sizeof(reply)) != sizeof(reply)) {
        sys_exit(122);
    }
    sys_close(report_fd);
    sys_exit(success_exit);
}

START(probe);

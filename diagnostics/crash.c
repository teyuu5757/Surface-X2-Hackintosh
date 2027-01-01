// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.7.4. Root asks the kernel to crash, to see that its last words are kept (drivers/storage/LastWords.h). The machine starts again.
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc != 2 || strcmp(argv[1], "yes")) { fputs("crash yes: the kernel crashes at once, and nothing is saved before\n", stderr); return 2; }
    sync();
    sleep(2);
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    syscall(SYS_reboot, 0x800 | 0x400 /* RB_PANIC, and RB_QUICK: at once, or all volumes are unmounted first */, "a crash that was asked for");
    fprintf(stderr, "refused: %s\n", strerror(errno));
    return 1;
}

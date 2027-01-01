// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A separate test PID 1 for M4. No persistent storage or system binaries.
#define DARWIN_SYSCALL_USE_SDK_TYPES
#include "../probe/common.h"
#include <sys/mount.h>

static int console;
static volatile uint32_t pages[512 * 1024];

static void number(const char *label, int value)
{
    static char buffer[10];
    fd_puts(console, label);
    if (value < 0) { fd_puts(console, "-"); value = -value; }
    unsigned pos = sizeof(buffer);
    do {
        buffer[--pos] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    sys_write(console, buffer + pos, sizeof(buffer) - pos);
}

static int make_pipe(int *reader, int *writer)
{
    register uint64_t nr __asm__("x16") = 42;
    register uint64_t r __asm__("x0");
    register uint64_t w __asm__("x1");
    unsigned failure;
    __asm__ volatile("svc #0x80\ncset %w2, cs"
        : "=r"(r), "=r"(w), "=r"(failure) : "r"(nr) : "cc", "memory");
    if (failure) return -1;
    *reader = (int)r;
    *writer = (int)w;
    return 0;
}

static void __attribute__((noreturn)) work(int reader, int writer)
{
    sys_close(reader);
    if (writer != report_fd) {
        if (darwin_syscall6(90, writer, report_fd, 0, 0, 0, 0, 0) != report_fd) sys_exit(126);
        sys_close(writer);
    }
    // Each child faults in 512 private pages, then verifies a distinct pattern.
    uint32_t tag = ((uint32_t)sys_getpid()) << 16;
    for (unsigned i = 0; i < 512; i++) pages[i * 1024] = tag | i;
    for (unsigned i = 0; i < 512; i++) if (pages[i * 1024] != (tag | i)) sys_exit(119);
    char *const argv[] = {(char *)"/probe.bin", 0};
    char *const env[] = {0};
    sys_execve(argv[0], argv, env);
    sys_exit(127);
}

static unsigned exercise(unsigned count)
{
    int reader, writer, child[12];
    if (make_pipe(&reader, &writer)) return 0;
    unsigned spawned = 0, reaped = 0, reports = 0;
    for (; spawned < count; ++spawned) {
        int pid = sys_fork();
        if (pid == 0) work(reader, writer);
        if (pid < 2) break;
        child[spawned] = pid;
    }
    sys_close(writer);
    // Twelve records are smaller than the pipe capacity. Replies can arrive in any order.
    for (unsigned i = 0; i < spawned; i++) {
        int status = -1;
        int pid = sys_wait4(child[i], &status, 0);
        if (pid == child[i] && status == (success_exit << 8)) ++reaped;
        else { number("wait pid=", pid); number(" raw status=", status); fd_puts(console, "\n"); }
    }
    for (unsigned i = 0; i < spawned; i++) {
        struct probe_record record;
        if (sys_read(reader, &record, sizeof(record)) != sizeof(record)) break;
        if (record.tag != record_magic || record.parent != 1 ||
            record.pagesize != 4096 || record.cpus != count) break;
        for (unsigned j = 0; j < spawned; j++)
            if (record.pid == child[j]) reports |= 1u << j;
    }
    sys_close(reader);
    if (reports != ((1u << count) - 1)) return 0;
    for (unsigned i = 0; i < 512; i++) if (pages[i * 1024]) return 0;
    return reaped;
}

__attribute__((noreturn, used, noinline, aligned(16384), section("__TEXT,__result")))
void finish(int pass, int pid, unsigned n, unsigned size, unsigned jobs, unsigned memory, unsigned state)
{
    __asm__ volatile("" :: "r"(pass), "r"(pid), "r"(n), "r"(size), "r"(jobs),
                     "r"(memory), "r"(state) : "memory");
    for (;;) sys_sleep_seconds(60);
}

__attribute__((used, noreturn)) static void init(void)
{
    console = sys_open("/dev/console", O_WRONLY, 0);
    int pid = sys_getpid();
    uint32_t n = hardware(HW_NCPU), size = hardware(HW_PAGESIZE), state = 0;
    int mib[] = {CTL_HW, HW_MEMSIZE};
    uint64_t bytes = 0;
    size_t len = sizeof(bytes);
    int ok = !sys_sysctl(mib, 2, &bytes, &len) && len == sizeof(bytes);
    static const char key[] = "kern.surface_m4";
    len = sizeof(state);
    int query = darwin_syscall6(274, (uint64_t)key, sizeof(key)-1, (uint64_t)&state, (uint64_t)&len, 0, 0, 0);
    static struct statfs fs;
    ok &= !darwin_syscall6(345, (uint64_t)"/", (uint64_t)&fs, 0, 0, 0, 0, 0);
    ok &= (fs.f_flags & (MNT_ROOTFS | MNT_RDONLY)) == (MNT_ROOTFS | MNT_RDONLY);
    const unsigned memory = (unsigned)(bytes >> 20);
    fd_puts(console, "\n======== SURFACE M4   SMP + memory ========\n");
    number("PID=",pid); number(" cpus=",n); number(" page=",size);
    number(" RAM MiB=", memory); number(" check=",state); fd_puts(console,"\n");
    unsigned jobs = pid == 1 && n >= 2 && n <= 12 && ok ? exercise(n) : 0;
    number("EL0 probe + wait4 exit 42, signal 0: ",jobs); number("/",n);
    int pass = console >= 0 && pid == 1 && n >= 2 && n <= 12 && ok && size == 4096 && jobs == n &&
               !query && len == sizeof(state) && !(bytes & 0x3fffffff) &&
               (memory == 4096 || memory == 8192 || memory == 12288) && state == ((memory << 8) | n);
    fd_puts(console, pass ? "\nSURFACE M4 PASS\n" : "\nSURFACE M4 FAIL\n");
    finish(pass, pid, n, size, jobs, memory, state);
}

START(init);

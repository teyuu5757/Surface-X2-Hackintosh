// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#define DARWIN_SYSCALL_USE_SDK_TYPES
#include "common.h"
#include <sys/mount.h>

// The arm64 Darwin SDK exposes the statfs64 layout as struct statfs.
// Check what PID 1 sees, independently of the kernel VFS observer.
static int check_root(void)
{
    static struct statfs info;
    static const char type[] = "mockfs";
    int err = 0;
    if (darwin_syscall6(345, (uint64_t)"/", (uint64_t)&info, 0, 0, 0, 0, &err) != 0)
        return -err;
    if ((info.f_flags & (MNT_ROOTFS | MNT_RDONLY)) != (MNT_ROOTFS | MNT_RDONLY))
        return 1;
    for (size_t i = 0; i < sizeof(type); i++)
        if (info.f_fstypename[i] != type[i]) return 2;
    return 0;
}

// Darwin returns both pipe descriptors in registers.
static int make_pipe(int *reader, int *writer)
{
    register uint64_t number __asm__("x16") = 42;
    register uint64_t first __asm__("x0");
    register uint64_t second __asm__("x1");
    unsigned int failed;
    __asm__ volatile("svc #0x80\ncset %w2, cs"
        : "=r"(first), "=r"(second), "=r"(failed) : "r"(number) : "memory", "cc");
    if (failed) return -1;
    *reader = (int)first;
    *writer = (int)second;
    return 0;
}

static int console;
static void field(const char *name, int value)
{
    fd_puts(console, name);
    if (value < 0) fd_puts(console, "-");
    static char digits[10];
    uint32_t number = value < 0 ? -(int64_t)value : value;
    unsigned int pos = sizeof(digits);
    do {
        digits[--pos] = '0' + number % 10;
        number /= 10;
    } while (number);
    sys_write(console, digits + pos, sizeof(digits) - pos);
}

// A read-only execution breakpoint here gives the VM observer the actual
// return values in x0..x7. The same program runs without a debugger on hardware.
__attribute__((noreturn, noinline, used, aligned(16384), section("__TEXT,__result")))
void finish(
    int pass, int init_pid, int fork_pid, int waited, int status,
    int probe_pid, int cpus, int page_size)
{
    __asm__ volatile("" :: "r"(pass), "r"(init_pid), "r"(fork_pid), "r"(waited),
                     "r"(status), "r"(probe_pid), "r"(cpus), "r"(page_size) : "memory");
    for (;;) sys_sleep_seconds(60);
}

__attribute__((used, noreturn)) static void init(void)
{
    console = sys_open("/dev/console", O_WRONLY, 0);
    const int pid = sys_getpid(), root = check_root();
    const uint32_t cpus = hardware(HW_NCPU), page_size = hardware(HW_PAGESIZE);
    int reader = -1, writer = -1, child = -1, waited = -1, status = -1;
    struct probe_record result = {0};
    ssize_t bytes = -1;
    fd_puts(console, "\n========== SURFACE M3   RAMDisk test ==========\n");
    field("init pid=", pid);
    field("  hw.ncpu=", cpus);
    field("  hw.pagesize=", page_size);
    fd_puts(console, "\n");
    if (root == 0) {
        fd_puts(console, "statfs64 /  type=mockfs  root=1  readonly=1\n");
    } else {
        field("statfs64 / failed (1=flags 2=type -errno) code=", root);
        fd_puts(console, "\n");
    }
    if (pid == 1 && root == 0 && make_pipe(&reader, &writer) == 0) {
        child = sys_fork();
        if (child == 0) {
            sys_close(reader);
            if (writer != report_fd) {
                if (darwin_syscall6(90, writer, report_fd, 0, 0, 0, 0, 0) != report_fd)
                    sys_exit(126);
                sys_close(writer);
            }
            char *const argv[] = {(char *)"/probe.bin", 0};
            char *const envp[] = {0};
            int rc = sys_execve(argv[0], argv, envp);
            field("execve /probe.bin errno=", -rc);
            fd_puts(console, "\n");
            sys_exit(127);
        }
        sys_close(writer);
        if (child > 1) {
            // One record fits well within the pipe capacity.
            waited = sys_wait4(child, &status, 0);
            if (waited == child)
                bytes = sys_read(reader, &result, sizeof(result));
        }
        sys_close(reader);
    }
    const int pass = console >= 0 && pid == 1 && root == 0 && cpus == 1 && page_size == 4096 &&
        child > 1 && waited == child && status == (success_exit << 8) &&
        bytes == sizeof(result) && result.tag == record_magic && result.pid == child &&
        result.parent == pid && result.cpus == cpus && result.pagesize == page_size;
    field("fork pid=", child);
    field("  /probe.bin pid=", result.pid);
    field("  ppid=", result.parent);
    field("\nwait4 pid=", waited);
    field("  exit_code=", status < 0 ? -1 : (status >> 8) & 255);
    field("  sig=", status < 0 ? -1 : status & 127);
    fd_puts(console, pass ? "\nSURFACE M3 PASS\n" : "\nSURFACE M3 FAIL\n");
    fd_puts(console, "================================================\n");
    finish(pass, pid, child, waited, status, result.pid, cpus, page_size);
}

START(init);

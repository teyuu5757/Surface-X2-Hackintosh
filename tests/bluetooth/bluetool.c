// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// When x1e-bluetool starts bluetoothd anew: its own source, with the system, the clock and bluetoothd played here. Times are in seconds from the moment in which it listens.
#undef NDEBUG
#include <assert.h>
#include <libproc.h>
#include <math.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static double now, ready, daemonBegan, jumpAt, jump, asks, answered, opened, kicked; static unsigned events[8];
static int *asked(void), *handled(void);
static void pass(double s) { now += s; if (now >= asks) *asked() = 1; if (now >= answered) *handled() = 1; }
static double wall(double t) { return 1798840327.9 + t + (t >= jumpAt ? jump : 0); }
static int f_usleep(unsigned us) { pass(us / 1e6); return 0; }
static uint64_t f_clock(int c) { assert(c == CLOCK_UPTIME_RAW); return (uint64_t)((now + 100) * 1e9); }
static int f_gettimeofday(struct timeval *t, void *z) { const double w = wall(now); t->tv_sec = (time_t)w; t->tv_usec = (suseconds_t)((w - floor(w)) * 1e6); return z != NULL; }
static int f_sysctl(const char *name, void *out, size_t *len, void *in, size_t n)
{
    if (!strcmp(name, "debug.surface_bt_event")) { assert(n == 4 && *(unsigned *)in < 8); ++events[*(unsigned *)in]; return 0; }
    assert(!strcmp(name, "debug.x1e_bt_stats"));
    *len = (size_t)snprintf(out, *len, "status=%d err=0 build=WCN7850\ntty: open=%d\n", now >= ready ? 2 : 1, now >= opened); return 0;
}
static int f_list(void *p, int bytes) { assert(bytes == 4096 * 4); ((pid_t *)p)[0] = 1; ((pid_t *)p)[1] = 77; ((pid_t *)p)[2] = 163; return now >= daemonBegan ? 3 : 2; }
static int f_path(int pid, void *p, uint32_t n) { return snprintf(p, n, "%s", pid == 163 ? "/usr/sbin/bluetoothd" : pid == 1 ? "/sbin/launchd" : "/tmp/bluetoothd"); }
static int f_info(int *name, unsigned count, void *p, size_t *n, void *in, size_t size)
{
    struct kinfo_proc *i = p; assert(count == 4 && name[0] == CTL_KERN && name[1] == KERN_PROC && name[2] == KERN_PROC_PID && name[3] == 163 && *n == sizeof(*i) && !in && !size);
    const double w = wall(daemonBegan); i->kp_proc.p_starttime.tv_sec = (time_t)w; i->kp_proc.p_starttime.tv_usec = (suseconds_t)((w - floor(w)) * 1e6); return 0;
}
static int f_spawn(pid_t *pid, const char *path, const void *a, const void *b, char *const argv[], char *const env[])
{
    (void)a; (void)b; (void)env; assert(kicked < 0 && !strcmp(path, "/bin/launchctl") && !strcmp(argv[1], "kickstart") && !strcmp(argv[3], "system/com.apple.bluetoothd")); kicked = now; *pid = 560; return 0;
}
static pid_t f_wait(pid_t p, int *st, int o) { (void)o; *st = 0; return p; }
#define usleep f_usleep
#define clock_gettime_nsec_np f_clock
#define gettimeofday f_gettimeofday
#define sysctlbyname f_sysctl
#define proc_listallpids f_list
#define proc_pidpath f_path
#define sysctl f_info
#define posix_spawn f_spawn
#define waitpid f_wait
#define main service
#define SURFACE_2076 1
#include "../../drivers/bluetooth/bluetool/x1e-bluetool.c"
#undef main
static int *asked(void) { return (int *)&g_asked; }
static int *handled(void) { return (int *)&g_handled_scripts; }

#define NEVER 1e9
static double run(double began, double asksAt, double readyAt)
{
    now = 0; daemonBegan = began; asks = asksAt; answered = asksAt < NEVER ? fmax(asksAt, readyAt) + 0.1 : NEVER; ready = readyAt; opened = NEVER; jumpAt = NEVER; kicked = -1; g_asked = g_handled_scripts = 0; memset(events, 0, sizeof(events));
    kick_bluetoothd_if_missed(); return kicked;
}
static int near(double a, double b) { return fabs(a - b) < 0.11; }

int main(void)
{
    g_log = OS_LOG_DEFAULT;
    // As on the Surface: bluetoothd began 1.08 s before, asked 0.74 s before, and the radio is ready. Until now 3 s.
    assert(near(run(-1.08, NEVER, 0), 0.5) && events[1] == 1 && events[5] == 1 && !events[6]);
    // It began just before: its question may be on the way, and it comes. Nobody is started anew.
    assert(run(-0.2, 0, 0) < 0 && run(-0.2, 0.3, 0) < 0 && run(-1.4, 0.05, 0) < 0 && !events[5]);
    // It began just before and does not ask: as soon as it is old enough.
    assert(near(run(-0.2, NEVER, 0), 1.3));
    // It asks, and the answer takes its time, for the radio is late: left alone.
    assert(run(-1.08, 0, 2) < 0 && run(-5, 0.2, 9) < 0);
    // It begins later than this service, or does not run: three seconds, as before. So it is if it asks for nothing then.
    assert(near(run(0.4, NEVER, 0), 3) && near(run(NEVER, NEVER, 0), 3) && run(0.4, 0.7, 0) < 0 && run(2.5, 2.8, 0) < 0);
    // The radio is ready only after ten seconds: what has been missed is known by then.
    assert(near(run(-1.08, NEVER, 10), 10) && near(run(4, NEVER, 10), 13));
    // The radio is never ready: nothing is done.
    assert(run(-1.08, NEVER, NEVER) < 0 && now > 180 && !events[1]);
    // It has the line open already: nobody is started anew.
    for (int i = 0; i < 2; ++i) { run(-1.08, NEVER, NEVER); now = 0; ready = 0; opened = i ? 0.3 : 0; kicked = -1; g_asked = g_handled_scripts = 0; kick_bluetoothd_if_missed(); assert(kicked < 0); }
    // The clock is set in between: by a month forwards it is an old one all the same, and backwards three seconds.
    for (int i = 0; i < 2; ++i) { now = 0; daemonBegan = -1.08; asks = answered = opened = NEVER; ready = 0; jumpAt = -0.5; jump = i ? -2e6 : 2.6e6; kicked = -1; g_asked = g_handled_scripts = 0; kick_bluetoothd_if_missed(); assert(near(kicked, i ? 3 : 0.5)); }
    puts("PASS bluetoothd is started anew as soon as it is known to have missed the service, and only then");
}

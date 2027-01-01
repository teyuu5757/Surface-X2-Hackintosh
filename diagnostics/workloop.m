// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What a kernel does when the dispatch library of macOS 27 tells it who holds a queue (kevent_id, fflags bit 0x200; kernel/patches/surface-desktop/0022).
//
//     clang -fobjc-arc -O1 -framework Foundation diagnostics/workloop.m -o workloop
//     ./workloop asks            the requests one by one, from outside. On a Mac with macOS 27.2.1 the named thread is never woken
//     ./workloop runs [SECONDS]  threads that wait for small queues on a common one, as locationd has them. It crashes, or hardly gets on, if they are
#import <Foundation/Foundation.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <mach/mach.h>

struct Event { uint64_t ident; int16_t filter; uint16_t flags; int32_t qos; uint64_t udata; uint32_t fflags, xflags; int64_t data; uint64_t ext[4]; };   // struct kevent_qos_s
int kevent_id(uint64_t, const struct Event *, int, struct Event *, int, void *, size_t *, unsigned);
enum { Wait = 4, Wake = 8, Owner = 0x80, Stale = 0x100, Named = 0x200, Add = 9 };       // NOTE_WL_*, and EV_ADD | EV_DISABLE
static uint64_t loop, word;
static _Atomic int back, hold;
static _Atomic uint32_t holder;
static struct Event event(uint32_t who, unsigned fflags, bool looks)
{
    struct Event e = {.ident = who, .filter = -17, .flags = Add, .qos = 0x8ff, .udata = loop, .fflags = fflags};
    if (looks) { e.ext[1] = (uint64_t)&word; e.ext[2] = 0x30fffffffe; e.ext[3] = word; }
    return e;
}
static int ask(const struct Event *e, int n) { struct Event out[2] = {}; const int rc = kevent_id(loop, e, n, out, 2, 0, 0, 0x403); return rc < 0 ? -errno : rc ? (int)out[0].data : 0; }
static uint32_t name(void) { return pthread_mach_thread_np(pthread_self()) | 3; }
static void *held(void *x)
{
    holder = name();
    while (!hold) usleep(500);
    const struct Event e = event(holder, Wait, false);
    (void)ask(&e, 1);
    back = 1;
    return x;
}
static void *waits(void *x) { const struct Event e[2] = {event(holder, (unsigned)(uintptr_t)x, true), event(name(), Wait, false)}; (void)ask(e, 2); return 0; }
// FIRST: the holder waits already when it is named. Otherwise it does so afterwards.
static bool woken(const char *what, bool first, unsigned fflags)
{
    pthread_t a, b;
    loop = (uint64_t)arc4random() << 8 | 1ull << 40;
    back = 0; holder = 0; hold = first;
    pthread_create(&a, 0, held, 0);
    while (!holder) usleep(100);
    usleep(30000);
    word = 0x60008000000000 | (holder & ~3u) | 2;
    pthread_create(&b, 0, waits, (void *)(uintptr_t)fflags);
    usleep(30000);
    hold = 1;
    usleep(30000);
    const bool early = back;
    printf("%-58s %s\n", what, early ? "its wait ends at once" : "it waits");
    return early;
}
static int asks(void)
{
    int plain = 0, named = 0;       // every request is made, whatever the one before it gave
    plain += woken("0x188 for a thread that waits", true, Wake | Owner | Stale);
    plain += woken("0x188 for one that waits later", false, Wake | Owner | Stale);
    named += woken("0x388 for a thread that waits", true, Wake | Owner | Stale | Named);
    named += woken("0x388 for one that waits later", false, Wake | Owner | Stale | Named);
    puts(plain == 2 && !named ? "PASS: as Apple's kernel" : "FAIL: not as Apple's kernel");
    return plain != 2 || named;
}

enum { small = 8, people = 5 };
static dispatch_queue_t queue[small];
static _Atomic long done, early;
static _Atomic int stop;
static void *comes(void *x)
{
    unsigned s = (unsigned)(uintptr_t)x * 7919 + 1;
    while (!stop) {
        __block volatile int ran = 0;
        const unsigned at = (s = s * 1103515245 + 12345) >> 16, busy = at >> 4 & 255;
        void (^b)(void) = ^{ for (volatile unsigned k = 0; k < busy; ++k) { } ran = 1; };
        if (at & 8) dispatch_sync(queue[at % small], b); else dispatch_async_and_wait(queue[at % small], b);
        early += !ran;
        ++done;
    }
    return 0;
}
int main(int c, char **v)
{
    if (c > 1 && !strcmp(v[1], "asks")) { const int rc = asks(); fflush(stdout); _exit(rc); }
    if (c < 2 || strcmp(v[1], "runs")) return 2;
    dispatch_queue_t common = dispatch_queue_create("common", DISPATCH_QUEUE_SERIAL);
    for (int i = 0; i < small; ++i) queue[i] = dispatch_queue_create_with_target("small", DISPATCH_QUEUE_SERIAL, common);
    for (uintptr_t i = 0; i < people; ++i) { pthread_t t; pthread_create(&t, 0, comes, (void *)i); }
    const int seconds = c > 2 ? atoi(v[2]) : 5;
    sleep(seconds);
    stop = 1;
    const bool good = !early && done > 1000 * seconds;
    printf("%ld waits in %d s, %ld returned before their turn\n%s\n", done, seconds, early, good ? "PASS" : "FAIL");
    fflush(stdout);
    _exit(!good);
}

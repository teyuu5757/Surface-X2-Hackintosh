// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// forget [SECONDS]: do all processors forget an address when the kernel says so? For kernel/patches/surface-desktop/0011. Six threads read and write
// a piece of memory of 1 to 5000 pages, so that their processors know its addresses. Then the piece
//   - is replaced by a new one at the same place: every thread has to see zeros, not what was there, and
//   - is made read only, all of it or a part: every write has to be refused, and what is outside the part has to stay writable.
// clang -O2 -o forget diagnostics/forget.c
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

enum { THREADS = 6, MOST = 5000 };
static size_t page, pages, from, to;
static volatile uint64_t *place;
static atomic_int step, ready, wrong;
static uint64_t mark;
static _Thread_local sigjmp_buf back;
static _Thread_local volatile sig_atomic_t trying;

static void refused(int number) { if (trying) siglongjmp(back, 1); signal(number, SIG_DFL); }
static volatile uint64_t *at(size_t index) { return place + index * page / 8; }
static void bad(const char *what, size_t index) { if (atomic_fetch_add(&wrong, 1) < 9) printf("WRONG %s, page %zu of %zu (%zu-%zu)\n", what, index, pages, from, to); }

static void all(int me, int kind)
{
    for (size_t i = me % 3; i < pages; i += kind == 0 ? 1 : 3) {     // Several threads at the same pages, each in a word of its own.
        volatile uint64_t *word = at(i) + me;
        if (kind == 0) { if (*word) bad("old content", i); *word = mark + i; }
        else if (kind == 1) {
            const int closed = i >= from && i < to;
            trying = 1;
            if (!sigsetjmp(back, 1)) { *word = mark + i; trying = 0; if (closed) bad("written though read only", i); }
            else { trying = 0; if (!closed) bad("refused though writable", i); }
            if (*word != mark + i) bad("other content", i);
        }
    }
}

static void *work(void *argument)
{
    const int me = (int)(intptr_t)argument;
    for (int seen = 0;;) {
        int now; while ((now = atomic_load(&step)) == seen) { }
        seen = now; if (now < 0) return NULL;
        all(me, (now - 1) & 1); atomic_fetch_add(&ready, 1);
    }
}

static void round_of_all(void) { atomic_store(&ready, 0); atomic_fetch_add(&step, 1); while (atomic_load(&ready) < THREADS) { } }

int main(int count, char **words)
{
    const time_t end = time(NULL) + (count > 1 ? atoi(words[1]) : 30); long rounds = 0; pthread_t threads[THREADS];
    page = (size_t)getpagesize(); struct sigaction action = { .sa_handler = refused, .sa_flags = SA_NODEFER };
    sigaction(SIGBUS, &action, NULL); sigaction(SIGSEGV, &action, NULL);
    place = mmap(NULL, MOST * page, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0); if (place == MAP_FAILED) return 2;
    for (int i = 0; i < THREADS; ++i) pthread_create(&threads[i], NULL, work, (void *)(intptr_t)i);
    for (; time(NULL) < end && !wrong; ++rounds) {
        pages = rounds % 4 == 0 ? 1 + arc4random_uniform(MOST) : rounds % 4 == 1 ? 1 + arc4random_uniform(4) : 1 + arc4random_uniform(300);
        mark = (uint64_t)rounds << 32 | 1;
        if (mmap((void *)place, pages * page, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED, -1, 0) == MAP_FAILED) return 2;
        round_of_all();
        from = arc4random_uniform((uint32_t)pages); to = from + 1 + arc4random_uniform((uint32_t)(pages - from));
        if (mprotect((void *)at(from), (to - from) * page, PROT_READ)) return 2;
        round_of_all();
    }
    atomic_store(&step, -1); for (int i = 0; i < THREADS; ++i) pthread_join(threads[i], NULL);
    printf("%s %ld rounds\n", wrong ? "FAIL" : "PASS", rounds); return wrong != 0;
}

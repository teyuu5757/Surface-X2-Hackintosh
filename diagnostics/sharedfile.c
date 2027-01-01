// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Do two programs see the same file? For changes to the kernel's pages, above all pages of 16 KB on tables of 4 KB, where each quarter of a page has an entry of its own.
//   sharedfile [ROUNDS] [FOLDER]
// Two programs have a file in memory, shared. In turns one writes words at random places, by the map or by pwrite(), and the other looks for them by its own map and
// by pread(). Between the rounds the map is made anew, rights come and go, and the file grows and shrinks: what is behind its end in the last page reads as zeros. A
// third map is private: what is written there must never reach the file. Prints one line; the exit code is 0 only if nothing was wrong.
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
enum { MOST = 1 << 20, TIMES = 64, STEP = 4096 };
static uint64_t next(uint64_t *s) { *s ^= *s << 13; *s ^= *s >> 7; return *s ^= *s << 17; }
static int wrong;
static void bad(const char *what, size_t at, uint64_t is, uint64_t should) { if (wrong++ < 8) fprintf(stderr, "WRONG %s at %zx: %llx instead of %llx\n", what, at, (unsigned long long)is, (unsigned long long)should); }
static uint64_t word(unsigned round, unsigned i) { return (uint64_t)(round + 1) * 0x9e3779b97f4a7c15ull ^ i * 0x100000001b3ull; }
// The same places for both programs, one in every quarter of a page now and then.
static size_t place(uint64_t *s, unsigned i, size_t size) { const size_t r = next(s) % (size / 8) * 8; return i % 4 ? r : (r & ~(size_t)(4 * STEP - 1)) + (i / 4 % 4) * STEP < size ? (r & ~(size_t)(4 * STEP - 1)) + (i / 4 % 4) * STEP : r; }
static void writes(int f, char *m, unsigned round, size_t size)
{
    uint64_t s = round * 7919 + 1; next(&s);
    for (unsigned i = 0; i < TIMES; ++i) { const size_t at = place(&s, i, size); const uint64_t w = word(round, (unsigned)(at / 8)); if (next(&s) & 1) *(volatile uint64_t *)(m + at) = w; else if (pwrite(f, &w, 8, (off_t)at) != 8) bad("pwrite", at, (uint64_t)errno, 0); }
}
static void looks(int f, const char *m, const char *own, unsigned round, size_t size)
{
    uint64_t s = round * 7919 + 1; next(&s); (void)own;
    for (unsigned i = 0; i < TIMES; ++i) {
        const size_t at = place(&s, i, size); const uint64_t w = word(round, (unsigned)(at / 8)); (void)next(&s); uint64_t r = 0;
        if (*(const volatile uint64_t *)(m + at) != w) bad("the map", at, *(const volatile uint64_t *)(m + at), w);
        if (pread(f, &r, 8, (off_t)at) != 8 || r != w) bad("pread", at, r, w);
    }
}
static char *map(int f, size_t size, int how) { char *m = mmap(0, size, PROT_READ | PROT_WRITE, how, f, 0); if (m == MAP_FAILED) { perror("mmap"); _exit(2); } return m; }
static void program(int me, const char *name, unsigned rounds, int in, int out)
{
    const int f = open(name, O_RDWR); if (f < 0) _exit(2);
    size_t size = MOST; char *m = map(f, size, MAP_SHARED), b = 0; const size_t page = (size_t)getpagesize();
    for (unsigned r = 0; r < rounds; ++r) {
        // Who writes goes first, and waits at the end of the round until the other has looked.
        const int writer = (int)(r % 2) == me;
        if (!writer && read(in, &b, 1) != 1) _exit(2);
        uint64_t s = r * 31 + 5; next(&s);
        // Both reckon the size of this round in the same way; the one whose turn it is makes it so.
        const size_t want = r % 5 == 4 ? page + next(&s) % (MOST - page) / 8 * 8 : MOST;
        if (want != size) { munmap(m, size); m = 0; }
        if (writer) {
            if (ftruncate(f, 0) || ftruncate(f, (off_t)want)) bad("ftruncate", want, (uint64_t)errno, 0);
            if (!m) m = map(f, want, MAP_SHARED);
            for (size_t at = want; at < ((want + page - 1) & ~(page - 1)); at += 8) if (*(volatile uint64_t *)(m + at)) { bad("behind the end", at, *(volatile uint64_t *)(m + at), 0); break; }
            writes(f, m, r, want);
            if (write(out, &b, 1) != 1 || read(in, &b, 1) != 1) _exit(2);
        } else {
            if (!m) m = map(f, want, MAP_SHARED);
            char *own = map(f, want, MAP_PRIVATE);
            looks(f, m, own, r, want);
            uint64_t t = r + 99; for (unsigned i = 0; i < 16; ++i) { const size_t at = next(&t) % (want / 8) * 8; const uint64_t was = *(volatile uint64_t *)(m + at); *(volatile uint64_t *)(own + at) = ~was; if (*(volatile uint64_t *)(m + at) != was) bad("a private page reaches the file", at, *(volatile uint64_t *)(m + at), was); if (*(volatile uint64_t *)(own + at) != ~was) bad("a private page", at, *(volatile uint64_t *)(own + at), ~was); }
            munmap(own, want);
            const size_t q = (next(&t) % (want / page)) * page; mprotect(m + q, page, PROT_READ); mprotect(m + q, page, PROT_READ | PROT_WRITE);
        }
        size = want;
        if (r % 3 == 2) { munmap(m, size); m = map(f, size, MAP_SHARED); }
        if (!writer && write(out, &b, 1) != 1) _exit(2);
    }
    _exit(wrong ? 1 : 0);
}
int main(int c, char **v)
{
    const unsigned rounds = c > 1 ? (unsigned)atoi(v[1]) : 2000; char name[1024]; snprintf(name, sizeof name, "%s/sharedfile.%d", c > 2 ? v[2] : ".", getpid()); signal(SIGPIPE, SIG_IGN);
    const int f = open(name, O_RDWR | O_CREAT | O_EXCL, 0600); if (f < 0 || ftruncate(f, MOST)) { perror(name); return 2; }
    int a[2], b[2]; if (pipe(a) || pipe(b)) return 2; pid_t p[2];
    for (int i = 0; i < 2; ++i) if (!(p[i] = fork())) { close(i ? a[1] : a[0]); close(i ? b[0] : b[1]); program(i, name, rounds, i ? a[0] : b[0], i ? b[1] : a[1]); }
    close(a[0]); close(a[1]); close(b[0]); close(b[1]); int all = 0; for (int i = 0; i < 2; ++i) { int st = 0; waitpid(p[i], &st, 0); all |= st; } unlink(name);
    printf("%s: %u rounds of a file that two programs share, pages of %d\n", all ? "WRONG" : "PASS", rounds, getpagesize()); return all ? 1 : 0;
}

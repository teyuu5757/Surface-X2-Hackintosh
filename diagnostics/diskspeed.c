// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How fast a disk is, past the system's cache: it reads and writes a file of its own, 2 GiB large, which is gone afterwards.
//
//     xcrun clang -O2 diagnostics/diskspeed.c -o diskspeed && ./diskspeed FOLDER [seconds for each line]
//
// Let the machine rest for a minute after its start, and run it twice.
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { most = 64, whole = 8 << 20 };
static const off_t size = 2048ll << 20;
static int fd, writes, ordered;
static size_t piece;
static double until;
static atomic_ullong total, count, place;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
static void *work(void *arg)
{
    void *b;
    unsigned seed = (unsigned)(uintptr_t)arg * 7919 + 1;
    if (posix_memalign(&b, 16384, piece)) return 0;
    memset(b, (int)seed, piece);
    while (now() < until) {
        off_t at;
        if (ordered) at = (off_t)(atomic_fetch_add(&place, piece) % size);
        else {
            const uint64_t high = (uint64_t)rand_r(&seed) << 16;
            at = (off_t)((high ^ (uint64_t)rand_r(&seed)) % (size / piece) * piece);
        }
        const ssize_t n = writes ? pwrite(fd, b, piece, at) : pread(fd, b, piece, at);
        if (n != (ssize_t)piece) { perror("io"); exit(1); }
        atomic_fetch_add(&total, n);
        atomic_fetch_add(&count, 1);
    }
    free(b);
    return 0;
}
// What was written counts only once the disk has said that it is safe.
static void measure(const char *name, size_t bytes, int programs, int write, int inOrder, double seconds)
{
    pthread_t t[most];
    total = count = place = 0;
    piece = bytes, writes = write, ordered = inOrder;
    const double from = now();
    until = from + seconds;
    for (int i = 0; i < programs; ++i) if (pthread_create(&t[i], 0, work, (void *)(uintptr_t)(i + 1))) exit(1);
    for (int i = 0; i < programs; ++i) pthread_join(t[i], 0);
    if (write) fcntl(fd, F_FULLFSYNC);
    const double took = now() - from;
    printf("%-36s %6.0f MB/s %8.0f a second %6.0f us each\n", name, total / took / 1e6, count / took, took * programs / count * 1e6);
    fflush(stdout);
}
int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "diskspeed FOLDER [seconds for each line]\n"); return 2; }
    const double seconds = argc > 2 ? atof(argv[2]) : 2;
    char path[1024], *b;
    snprintf(path, sizeof path, "%s/surface-diskspeed.tmp", argv[1]);
    if ((fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600)) < 0) { perror(path); return 1; }
    unlink(path);
    if (fcntl(fd, F_NOCACHE, 1) || posix_memalign((void **)&b, 16384, whole)) { perror("start"); return 1; }
    for (unsigned i = 0; i < whole; ++i) b[i] = (char)(i * 2654435761u >> 13);
    const double from = now();
    for (off_t at = 0; at < size; at += whole) if (pwrite(fd, b, whole, at) != whole) { perror("write"); return 1; }
    fcntl(fd, F_FULLFSYNC);
    printf("%-36s %6.0f MB/s\n", "write in order, 1 program, 8 MiB", size / (now() - from) / 1e6);
    measure("read in order, 1 program, 4 MiB", 4 << 20, 1, 0, 1, seconds);
    measure("read in order, 4 programs, 1 MiB", 1 << 20, 4, 0, 1, seconds);
    measure("read anywhere, 1 program, 4 KiB", 4096, 1, 0, 0, seconds);
    measure("read anywhere, 16 programs, 4 KiB", 4096, 16, 0, 0, seconds);
    measure("read anywhere, 32 programs, 4 KiB", 4096, 32, 0, 0, seconds);
    measure("write anywhere, 16 programs, 4 KiB", 4096, 16, 1, 0, seconds);
    measure("write in order, 4 programs, 1 MiB", 1 << 20, 4, 1, 1, seconds);
    return 0;
}

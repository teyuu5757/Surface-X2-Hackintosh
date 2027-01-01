// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.6. Runs on the Surface, in the macOS from the external disk, as root: copies the prepared system from there to our own three
// partitions of the internal disk, byte by byte, and reads everything back.
//
//   install SUMS            says what it would do
//   install SUMS --write    does it
//
// SUMS has a line for each part: name, bytes, SHA-256, and a map with a bit for each piece of 4 MiB, 1 if there is anything in it but zeros
// (installer/internal_image.py, describe). Pieces of zeros are not on the external disk; they are written like the others, and all sums are
// of the whole. The parts are partitions of the type PAYLOAD on the external disk, known by their names. The targets are the partitions of our three types on the disk that
// drivers/storage/SurfaceNVMe.cpp serves, and that driver writes to no others: this program could not touch Windows if it wanted to.
// The start partition is emptied first and filled last. Without it the internal disk has nothing to start, so a copy that was interrupted
// leaves Windows and the external disk as they were.
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/disk.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#ifndef TARGET
#define TARGET "SurfaceNVMeDisk"
#define OUTSIDE(e, inside) (!(inside))
#else
#define OUTSIDE(e, inside) true         // tests/storage/test_install.py: both disks are images
#endif
// installer/disk_layout.py
#define PAYLOAD "AC7CA2EF-2AD4-464D-B9FA-D5054C8DE961"
enum { Boot, Isc, System, Parts, Piece = 4 << 20 };
static const char *const names[Parts] = {"boot", "isc", "system"};
static const char *const types[Parts] = {"41898BF9-D498-4671-A279-81D49CC53388", "69646961-6700-11AA-AA11-00306543ECAC",
                                         "7C3457EF-0000-11AA-AA11-00306543ECAC"};
typedef struct { char disk[32]; uint64_t bytes; } Place;
static Place from[Parts], to[Parts];
static uint64_t size[Parts];
static uint8_t sum[Parts][CC_SHA256_DIGEST_LENGTH], *map[Parts];
static uint8_t *piece;

static _Noreturn void stop(const char *what, const char *which)
{
    fprintf(stderr, "STOP: %s%s%s\n", what, which ? ": " : "", which ? which : "");
    exit(1);
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }

static bool text(io_registry_entry_t e, CFStringRef key, char *out, unsigned room)
{
    CFTypeRef v = IORegistryEntryCreateCFProperty(e, key, NULL, 0);
    const bool ok = v && CFGetTypeID(v) == CFStringGetTypeID() && CFStringGetCString(v, out, room, kCFStringEncodingUTF8);
    if (v) CFRelease(v);
    return ok;
}
static uint64_t number(io_registry_entry_t e, CFStringRef key)
{
    int64_t n = 0;
    CFTypeRef v = IORegistryEntryCreateCFProperty(e, key, NULL, 0);
    if (v && CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue(v, kCFNumberSInt64Type, &n);
    if (v) CFRelease(v);
    return (uint64_t)n;
}
static bool below(io_registry_entry_t e, const char *class)
{
    io_registry_entry_t at = e, up;
    IOObjectRetain(at);
    bool found = false;
    while (!found && IORegistryEntryGetParentEntry(at, kIOServicePlane, &up) == KERN_SUCCESS) {
        IOObjectRelease(at);
        at = up;
        found = IOObjectConformsTo(at, class);
    }
    IOObjectRelease(at);
    return found;
}
static void put(Place *p, const char *disk, uint64_t bytes, const char *name)
{
    if (p->bytes) stop("there are two of", name);
    snprintf(p->disk, sizeof(p->disk), "/dev/r%s", disk);
    p->bytes = bytes;
}
static void look(void)
{
    io_iterator_t all;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOMedia"), &all)) stop("no list of disks", NULL);
    for (io_registry_entry_t e; (e = IOIteratorNext(all)); IOObjectRelease(e)) {
        char type[64], disk[24];
        io_name_t name;
        if (!text(e, CFSTR("Content"), type, sizeof(type)) || !text(e, CFSTR("BSD Name"), disk, sizeof(disk)) ||
            IORegistryEntryGetName(e, name)) continue;
        const bool inside = below(e, TARGET);
        for (unsigned i = 0; i < Parts; ++i) {
            char wanted[32];
            snprintf(wanted, sizeof(wanted), "Surface X2 %s", names[i]);
            if (OUTSIDE(e, inside) && !strcasecmp(type, PAYLOAD) && !strcmp(name, wanted)) put(&from[i], disk, number(e, CFSTR("Size")), wanted);
            // macOS has names of its own for the two types of Apple's.
            const bool apple = (i == Isc && !strcmp(type, "Apple_APFS_ISC")) || (i == System && !strcmp(type, "Apple_APFS"));
            if (inside && (!strcasecmp(type, types[i]) || apple)) put(&to[i], disk, number(e, CFSTR("Size")), names[i]);
        }
    }
    IOObjectRelease(all);
}
static void read_sums(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) stop("cannot read", path);
    char *line = NULL;
    size_t room = 0;
    while (getline(&line, &room, f) > 0) {
        char name[16], hex[65];
        unsigned long long n;
        int at = 0;
        if (sscanf(line, "%15s %llu %64[0-9a-f] %n", name, &n, hex, &at) != 3 || strlen(hex) != 64 || !at) stop("unexpected line in", path);
        for (unsigned i = 0; i < Parts; ++i) if (!strcmp(name, names[i])) {
            const uint64_t bytes = ((n + Piece - 1) / Piece + 7) / 8;
            if (size[i] || !n || n % 4096) stop("unexpected size of", name);
            size[i] = n;
            for (unsigned b = 0; b < sizeof(sum[i]); ++b) { unsigned v; sscanf(hex + 2 * b, "%2x", &v); sum[i][b] = (uint8_t)v; }
            if (!(map[i] = calloc(1, bytes))) stop("no memory", NULL);
            uint64_t have = 0;
            for (const char *c = line + at; *c && *c != '\n'; ++c, ++have) {
                const char *all = "0123456789abcdef", *v = strchr(all, *c);
                if (!v || have / 2 >= bytes) stop("unexpected map of", name);
                map[i][have / 2] |= (uint8_t)((unsigned)(v - all) << (have % 2 ? 0 : 4));
            }
            if (have != 2 * bytes) stop("a map of another length for", name);
        }
    }
    free(line);
    fclose(f);
    for (unsigned i = 0; i < Parts; ++i) if (!size[i]) stop("no sum for", names[i]);
}
static void all_of(int fd, bool writing, uint64_t at, unsigned n, const char *what)
{
    for (unsigned done = 0; done < n;) {
        const ssize_t rc = writing ? pwrite(fd, piece + done, n - done, (off_t)(at + done)) : pread(fd, piece + done, n - done, (off_t)(at + done));
        if (rc <= 0) { perror(writing ? "write" : "read"); stop(writing ? "cannot write" : "cannot read", what); }
        done += (unsigned)rc;
    }
}
static void settle(int fd, const char *what)
{
#ifdef DKIOCSYNCHRONIZE
    dk_synchronize_t s = {0};
    if (ioctl(fd, DKIOCSYNCHRONIZE, &s)) stop("the disk does not say that it has written", what);
#endif
}
static bool filled(unsigned i, uint64_t at) { return map[i][at / Piece / 8] >> (7 - at / Piece % 8) & 1; }
// The whole of a part passes by, and its sum at the end is compared with the one that was brought. OUT: the target, -1 to read only.
static void pass(int in, int out, unsigned i, const char *what)
{
    CC_SHA256_CTX c;
    uint8_t got[CC_SHA256_DIGEST_LENGTH];
    const double begin = now();
    double said = begin;
    CC_SHA256_Init(&c);
    for (uint64_t at = 0; at < size[i]; at += Piece) {
        const unsigned n = size[i] - at < Piece ? (unsigned)(size[i] - at) : Piece;
        if (out >= 0 && !filled(i, at)) memset(piece, 0, n);
        else all_of(in, false, at, n, names[i]);
        CC_SHA256_Update(&c, piece, n);
        if (out >= 0) all_of(out, true, at, n, names[i]);
        const double t = now();
        if (t - said > 5 || at + n == size[i]) {
            said = t;
            printf("  %-6s %s %5.1f of %5.1f GiB, %4.0f MB/s\n", names[i], what, (double)(at + n) / (1 << 30), (double)size[i] / (1 << 30),
                   (double)(at + n) / 1e6 / (t - begin + 1e-3));
            fflush(stdout);
        }
    }
    CC_SHA256_Final(got, &c);
    if (memcmp(got, sum[i], sizeof(got))) stop(out >= 0 ? "the source is not what was prepared" : "what was read back differs", names[i]);
}

// macOS opens no container that says it is larger than its partition (27.3-0.1.6: by 1 MiB, noticed only after everything was copied).
static void container(unsigned i)
{
    const int fd = open(from[i].disk, O_RDONLY);
    if (fd < 0) { perror(from[i].disk); stop("cannot open the prepared part (sudo?)", names[i]); }
    all_of(fd, false, 0, 4096, names[i]);
    close(fd);
    uint32_t block;
    uint64_t blocks;
    memcpy(&block, piece + 36, 4);
    memcpy(&blocks, piece + 40, 8);
    if (memcmp(piece + 32, "NXSB", 4) || !block || blocks > size[i] / block || blocks > to[i].bytes / block) stop("the container does not fit its partition", names[i]);
}

int main(int argc, char **argv)
{
    if (argc < 2 || argc > 3 || (argc == 3 && strcmp(argv[2], "--write"))) { fprintf(stderr, "usage: %s SUMS [--write]\n", argv[0]); return 2; }
    const bool writes = argc == 3;
    if (posix_memalign((void **)&piece, 16384, Piece)) stop("no memory", NULL);
    read_sums(argv[1]);
    look();
    for (unsigned i = 0; i < Parts; ++i) {
        if (!from[i].bytes) stop("not on the external disk", names[i]);
        if (!to[i].bytes) stop("no partition on the internal disk for", names[i]);
        printf("%-6s %s -> %s  %llu MiB, there is room for %llu MiB\n", names[i], from[i].disk, to[i].disk, size[i] >> 20, to[i].bytes >> 20);
        if (from[i].bytes < size[i] || to[i].bytes < size[i]) stop("too small", names[i]);
        if (i != Boot) container(i);
    }
    if (!writes) { printf("Nothing was written. With --write the three partitions on the right are overwritten.\n"); return 0; }
    // All of them stay open to the end: nobody else can take one while it is half written.
    int in[Parts], out[Parts];
    for (unsigned i = 0; i < Parts; ++i) {
        in[i] = open(from[i].disk, O_RDONLY);
        // macOS looks at a partition for a moment after somebody else had it.
        for (unsigned n = 0; (out[i] = open(to[i].disk, O_RDWR | O_EXLOCK | O_NONBLOCK)) < 0 && errno == EBUSY && n < 40; ++n) usleep(250000);
        if (in[i] < 0 || out[i] < 0) { perror(in[i] < 0 ? from[i].disk : to[i].disk); stop("cannot open the partitions of", names[i]); }
    }
    memset(piece, 0, 1 << 20);
    all_of(out[Boot], true, 0, 1 << 20, "boot");
    settle(out[Boot], "boot");
    for (int i = System; i >= Boot; --i) {
        pass(in[i], out[i], (unsigned)i, "written");
        settle(out[i], names[i]);
        pass(out[i], -1, (unsigned)i, "checked");
    }
    for (unsigned i = 0; i < Parts; ++i) { close(in[i]); close(out[i]); }
    printf("PASS: the system is on the internal disk, and every byte was read back\n");
    return 0;
}

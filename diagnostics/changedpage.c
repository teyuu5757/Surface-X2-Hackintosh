// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Is a program refused when a page of it is not what was signed? For changes to the kernel's pages and to how it checks them (kernel/patches/surface-desktop/0010, 0029,
// 0030, 0038). Files are signed in blocks of 16 KB, and every quarter of a block has to count.
//   changedpage [FOLDER]
// The program makes copies of itself. One is left as it is and has to run. In each of the others one byte is changed, in another quarter of another block of a
// table that lies beside the code and that the copy reads all through: it has to be ended by the system before it can say what it read. To be built with
// clang -O2, which signs it. Prints one line; the exit code is 0 only if all was as it should be.
#include <errno.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
enum { BLOCK = 16384, BLOCKS = 12, QUARTER = 4096 };
#define S4(x) x, x + 1, x + 2, x + 3
#define S16(x) S4(x), S4(x + 4), S4(x + 8), S4(x + 12)
#define S64(x) S16(x), S16(x + 16), S16(x + 32), S16(x + 48)
#define S256(x) S64(x), S64(x + 64), S64(x + 128), S64(x + 192)
#define S1K(x) S256(x), S256(x + 256), S256(x + 512), S256(x + 768)
#define S4K(x) S1K(x), S1K(x + 1024), S1K(x + 2048), S1K(x + 3072)
__attribute__((aligned(BLOCK), used)) static const uint32_t table[BLOCKS * BLOCK / 4] = {S4K(0x5a000000), S4K(0x5a001000), S4K(0x5a002000), S4K(0x5a003000), S4K(0x5a004000), S4K(0x5a005000), S4K(0x5a006000), S4K(0x5a007000), S4K(0x5a008000), S4K(0x5a009000), S4K(0x5a00a000), S4K(0x5a00b000)};
static int run(const char *name) { pid_t p; char *a[] = {(char *)name, "read", 0}; if (posix_spawn(&p, name, 0, 0, a, environ)) return -errno; int st = 0; while (waitpid(p, &st, 0) < 0 && errno == EINTR) {} return st; }
int main(int c, char **v)
{
    if (c > 1 && !strcmp(v[1], "read")) { for (unsigned i = 0; i < BLOCKS * BLOCK / 4; ++i) if (((volatile const uint32_t *)table)[i] != 0x5a000000u + i) return 42; return 7; }
    char self[1024], name[1100]; uint32_t n = sizeof self; if (_NSGetExecutablePath(self, &n)) return 2;
    const int f = open(self, O_RDONLY); const off_t size = lseek(f, 0, SEEK_END); uint8_t *file = malloc((size_t)size); if (f < 0 || pread(f, file, (size_t)size, 0) != size) { perror(self); return 2; } close(f);
    const uint8_t *at = memmem(file, (size_t)size, table, 4096); if (!at) { fputs("the table is not in the file\n", stderr); return 2; }
    const size_t from = (size_t)(at - file); int wrong = 0, refused = 0;
    for (int k = -1; k < BLOCKS; ++k) {
        // Block K is changed in its quarter K % 4, near its beginning, its middle or its end.
        const size_t where = from + (size_t)(k < 0 ? 0 : k) * BLOCK + (size_t)(k < 0 ? 0 : k % 4) * QUARTER + (k % 3 == 0 ? 0 : k % 3 == 1 ? 2048 : 4095);
        snprintf(name, sizeof name, "%s/changedpage.%d.%d", c > 1 ? v[1] : ".", getpid(), k + 1);
        if (k >= 0) file[where] ^= 0x10;
        const int o = open(name, O_WRONLY | O_CREAT | O_EXCL, 0700); if (o < 0 || write(o, file, (size_t)size) != size) { perror(name); return 2; } close(o);
        if (k >= 0) file[where] ^= 0x10;
        const int st = run(name); unlink(name);
        if (k < 0) { if (!WIFEXITED(st) || WEXITSTATUS(st) != 7) { fprintf(stderr, "WRONG the unchanged copy did not run: %x\n", st); ++wrong; } }
        else if (WIFSIGNALED(st) && (WTERMSIG(st) == SIGKILL || WTERMSIG(st) == SIGBUS)) ++refused;
        else { fprintf(stderr, "WRONG block %d, quarter %d: %s\n", k, k % 4, st < 0 ? "not started" : WIFEXITED(st) && WEXITSTATUS(st) == 42 ? "the program read the changed byte" : "it ended in another way"); ++wrong; }
    }
    printf("%s: %d of %d changed copies refused, the unchanged one ran, pages of %d\n", wrong ? "WRONG" : "PASS", refused, BLOCKS, getpagesize()); return wrong ? 1 : 0;
}

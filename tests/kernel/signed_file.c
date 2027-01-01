// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.9.3. The functions of surface-desktop/0010 (all cores check a signed file) as they stand in the patch, over stand-ins for the kernel: a file, its
// table of digests, threads. test_signed_file.py takes them out of the patch into body.inc.
#include <CommonCrypto/CommonDigest.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <unistd.h>
#undef PAGE_SIZE
#undef PAGE_SHIFT
#define PAGE_SIZE 4096
#define PAGE_SHIFT 12
#define CS_HASH_MAX_SIZE 48
#define EBADEXEC 85
#define IO_NOAUTH 0x8000
#define UIO_READ 0
#define UIO_SYSSPACE 2
#define Z_WAITOK 0
#define KERN_SUCCESS 0
#define THREAD_UNINT 0
#define THREAD_AWAKENED 0
#define THREAD_CONTINUE_NULL 0
typedef int kern_return_t, wait_result_t, integer_t;
typedef uintptr_t vm_size_t, vm_offset_t;
typedef void *event_t, *kauth_cred_t, *proc_t;
typedef struct Thread { pthread_t t; } *thread_t;
typedef void (*thread_continue_t)(void *, wait_result_t);
typedef struct { int fd; uint64_t broken; int fault; } *vnode_t;
typedef struct { const uint8_t *table; uint64_t slots; } CS_CodeDirectory;
struct cs_blob { const char *csb_mem_kaddr; size_t csb_mem_size; off_t csb_base_offset; };
union cs_hash_union { CC_SHA256_CTX sha256ctx; };
struct cs_hash { size_t cs_size; void (*cs_init)(void *); void (*cs_update)(void *, const void *, size_t); void (*cs_final)(void *, void *); };
static void begin(void *c) { CC_SHA256_Init(c); }
static void more(void *c, const void *d, size_t n) { CC_SHA256_Update(c, d, (CC_LONG)n); }
static void done(void *h, void *c) { CC_SHA256_Final(h, c); }
static const struct cs_hash sha256 = {32, begin, more, done};
#define os_add_overflow(a, b, r) __builtin_add_overflow(a, b, r)
#define relaxed memory_order_relaxed
#define acquire memory_order_acquire
#define acq_rel memory_order_acq_rel
#define A(p) ((_Atomic __typeof__(*(p)) *)(p))
#define os_atomic_inc(p, m) (atomic_fetch_add_explicit(A(p), 1, memory_order_##m) + 1)
#define os_atomic_dec(p, m) (atomic_fetch_sub_explicit(A(p), 1, memory_order_##m) - 1)
#define os_atomic_inc_orig(p, m) atomic_fetch_add_explicit(A(p), 1, memory_order_##m)
#define os_atomic_add_orig(p, n, m) atomic_fetch_add_explicit(A(p), n, memory_order_##m)
#define os_atomic_load(p, m) atomic_load_explicit(A(p), memory_order_##m)
#define memory_order_memory_order_relaxed memory_order_relaxed
#define memory_order_memory_order_acquire memory_order_acquire
#define memory_order_memory_order_acq_rel memory_order_acq_rel
static int swap(int *p, int was, int now) { return atomic_compare_exchange_strong(A(p), &was, now); }
#define os_atomic_cmpxchg(p, a, b, m) swap(p, a, b)
static unsigned long cs_validate_page_bad_hash, cs_native4k_full_blocks;
static void *kernproc;
static void *kalloc_data(size_t n, int f) { (void)f; return malloc(n); }
static void kfree_data(void *p, size_t n) { memset(p, 0xee, n); free(p); }
static proc_t current_proc(void) { return (void *)1; }
static atomic_int threads, most, authorised;
static int vn_rdwr(int rw, vnode_t v, char *to, int n, off_t at, int space, int flags, kauth_cred_t cred, int *resid, proc_t p)
{
    (void)rw; (void)space;
    assert(cred == (void *)7 && ((flags == IO_NOAUTH && p == kernproc) || (!flags && p == (void *)1)));
    if (!flags) authorised = 1;
    if (v->fault && (uint64_t)at <= v->broken && v->broken < (uint64_t)at + n) { if (v->fault == 1) return EIO; *resid = 5; return 0; }
    assert(pread(v->fd, to, n, at) == n);
    if (!v->fault && (uint64_t)at <= v->broken && v->broken < (uint64_t)at + n) to[v->broken - at] ^= 1;
    return 0;
}
static const uint8_t *hashes(const CS_CodeDirectory *cd, uint32_t page, size_t len, const char *lo, const char *hi) { (void)lo; (void)hi; return page < cd->slots ? cd->table + page * len : 0; }
// The kernel's threads and its way to wait for something.
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cond = PTHREAD_COND_INITIALIZER; static __thread event_t waits; static __thread unsigned long seen; static unsigned long wakes; static int refuse;
static void assert_wait(event_t e, int how) { (void)how; pthread_mutex_lock(&lock); waits = e; seen = wakes; pthread_mutex_unlock(&lock); }
static thread_t current_thread(void) { return 0; }
static void clear_wait(thread_t t, int r) { (void)t; (void)r; waits = 0; }
static int thread_block(int c) { (void)c; pthread_mutex_lock(&lock); while (waits && seen == wakes) pthread_cond_wait(&cond, &lock); waits = 0; pthread_mutex_unlock(&lock); return 0; }
static void thread_wakeup(event_t e) { (void)e; pthread_mutex_lock(&lock); ++wakes; pthread_cond_broadcast(&cond); pthread_mutex_unlock(&lock); }
struct Start { thread_continue_t f; void *arg; };
static void *run(void *x) { struct Start s = *(struct Start *)x; free(x); int n = ++threads, m = most; while (n > m && !atomic_compare_exchange_weak(&most, &m, n)) {} s.f(s.arg, 0); return 0; }
static uint32_t processor_avail_count = 12;
static integer_t thread_kern_get_pri(thread_t t) { (void)t; return 37; }
static kern_return_t kernel_thread_start_priority(thread_continue_t f, void *arg, integer_t pri, thread_t *out)
{
    assert(pri == 37);
    if (refuse && !--refuse) return 5;
    struct Start *s = malloc(sizeof *s); *s = (struct Start){f, arg}; pthread_t t; assert(!pthread_create(&t, 0, run, s)); pthread_detach(t); *out = 0; return KERN_SUCCESS;
}
static kern_return_t thread_terminate(thread_t t) { (void)t; --threads; return 0; }
static void thread_deallocate(thread_t t) { (void)t; }
static void *vfs_context_current(void) { return 0; }
#include "body.inc"

static struct cs_native4k_job job(vnode_t v, const struct cs_blob *b, const CS_CodeDirectory *cd, uint8_t *out, uint64_t limit)
{
    return (struct cs_native4k_job){.vp = v, .blob = b, .cd = cd, .md = &sha256, .storage = out, .cred = (void *)7, .limit = limit};
}
int main(int c, char **v)
{
    (void)c;
    const uint64_t sizes[] = {1, 4096, 4097, 16384, 16385, 131072, 1048575, 1048576, 1048577, 3 * 1048576 + 20000, 40 * 1048576ull + 5};
    const off_t base = 16384;                                       // a file with several architectures
    const uint64_t most_ = sizes[10];
    uint8_t *data = malloc(most_); uint64_t r = 88172645463325252ull;
    for (uint64_t i = 0; i < most_; ++i) { if (!(i & 7)) { r ^= r << 13; r ^= r >> 7; r ^= r << 17; } data[i] = (uint8_t)(r >> 8 * (i & 7)); }
    const int fd = open(v[1], O_RDWR | O_CREAT | O_TRUNC, 0600); assert(fd >= 0 && pwrite(fd, data, most_, base) == (ssize_t)most_);
    for (unsigned k = 0; k < sizeof sizes / 8; ++k) {
        const uint64_t limit = sizes[k], slots = (limit + 16383) >> 14, pages = (limit + 4095) >> 12;
        uint8_t *table = malloc(slots * 32), *want = malloc(pages * 32), *out = calloc(pages + 1, 32);
        for (uint64_t i = 0; i < slots; ++i) CC_SHA256(data + (i << 14), (CC_LONG)MIN(16384, limit - (i << 14)), table + 32 * i);
        for (uint64_t i = 0; i < pages; ++i) CC_SHA256(data + (i << 12), (CC_LONG)MIN(4096, limit - (i << 12)), want + 32 * i);
        const CS_CodeDirectory cd = {table, slots}; const struct cs_blob blob = {(const char *)table, slots * 32, base}; const uint8_t none[32] = {0};
        __typeof__(*(vnode_t)0) file = {fd, ~0ull, 0};
        for (int again = 0; again < 20; ++again) {
            memset(out, 0, (pages + 1) * 32); cs_native4k_full_blocks = 0; authorised = 0;
            refuse = again % 5;                                     // no threads to be had: whoever asked does it alone
            struct cs_native4k_job j = job(&file, &blob, &cd, out, limit);
            assert(!cs_native4k_all(&j) && !memcmp(out, want, pages * 32) && !memcmp(out + pages * 32, none, 32) && cs_native4k_full_blocks == slots && authorised);
            assert(!j.helpers);
        }
        // One bit wrong, at the beginning, the end, and in between; a disk that fails, or gives less.
        for (int n = 0; n < 60; ++n) {
            r ^= r << 13; r ^= r >> 7; r ^= r << 17;
            const uint64_t at = n == 0 ? 0 : n == 1 ? limit - 1 : r % limit;
            file.broken = base + at; file.fault = n % 5 == 3 ? 1 : n % 5 == 4 ? 2 : 0;
            struct cs_native4k_job j = job(&file, &blob, &cd, out, limit);
            assert(cs_native4k_all(&j) == (file.fault ? EIO : EBADEXEC) && !j.helpers);
        }
        // A signature for fewer blocks than there are.
        const CS_CodeDirectory shorter = {table, slots - 1}; file.broken = ~0ull; file.fault = 0;
        struct cs_native4k_job j = job(&file, &blob, &shorter, out, limit);
        assert(cs_native4k_all(&j) == EBADEXEC);
        free(table); free(want); free(out);
    }
    assert(!cs_native4k_helpers);                                   // every helper is counted out again
    assert(most >= 2);                                              // and they did work side by side: 11 on a Mac with nothing else to do, fewer on a busy one
    // Many at once: the helpers stay within their number, and everybody is right.
    puts("PASS a signed file by all cores: the digests of one core, every wrong bit found, disks that fail, no threads to be had");
    close(fd); unlink(v[1]);
}

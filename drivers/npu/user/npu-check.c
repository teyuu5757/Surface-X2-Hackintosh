// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// npu-check: does the NPU calculate, and is what it says right? For the Surface, as root. It goes from the simplest to the hardest, says each step
// before the next one begins, and ends with the first that is wrong, so that its last line tells where:
//
//   1 a program is made on the NPU          5 weights of four bits
//   2 a thousand small calls                6 products by the matrix unit, and that it was that unit
//   3 what the module finds: units, memory  7 all of it without touching the caches ("coherent"), as other programs do it (27.3-0.5.0)
//   4 products by the vector units
//
// The library and the module on the NPU are Guoguang's (cdsp-npu, eb4b443; BSD-2-Clause-Patent). His library is compiled in, for step 6 has to
// reach its connection to the driver.
#include "../../../third_party/snapdragon-hackintosh/cdsp-npu/libcdsprpc.c"
#include <math.h>
#include <time.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
static uint32_t dice = 2076;
static uint32_t roll(void) { dice ^= dice << 13; dice ^= dice >> 17; dice ^= dice << 5; return dice; }

// ROUNDS of small calls, each with another number. The mean time in microseconds, or -1.
static double small(x1e_npu_session_t *s, uint32_t module, int rounds)
{
    const double from = now();
    for (int i = 0; i < rounds; ++i) {
        uint32_t in = roll(), out[4] = {0};
        x1e_npu_arg_t a[2] = {{&in, sizeof in, 0, 0}, {out, sizeof out, 0, 0}};
        const int rc = x1e_npu_invoke(s, module, X1E_NPU_SCALARS_MAKE(X1E_NPU_SKEL_METHOD_ECHO, 1u, 1u), a, 5000);
        if (rc || out[0] != (in ^ 0x5A5A1234u)) { printf("  call %d: rc=%d, %#x instead of %#x\n", i, rc, out[0], in ^ 0x5A5A1234u); return -1; }
    }
    return (now() - from) * 1000 / rounds;
}

// C = A * B with N x N numbers of 16 bits, ROUNDS times with other numbers in the same memory, every result compared with the processor's own.
static int multiply(x1e_npu_session_t *s, uint32_t module, uint32_t n, uint32_t flags, int rounds)
{
    const size_t bytes = (size_t)n * n * 2;
    x1e_npu_buf_t a, b, c;
    double spent = 0, worst = 0;
    int wrong = 0, rc = 0;
    if (x1e_npu_alloc(s, bytes, 0, &a) || x1e_npu_alloc(s, bytes, 0, &b) || x1e_npu_alloc(s, bytes, 0, &c)) { printf("  no memory\n"); return -1; }
    __fp16 *A = a.cpu_ptr, *B = b.cpu_ptr, *C = c.cpu_ptr;
    float *want = malloc((size_t)n * n * 4);
    for (int k = 0; k < rounds && !rc; ++k) {
        // In every second round half of the numbers are zero: a sum may not go wrong by a product that is zero (floats.h).
        const uint32_t none = k & 1;
        for (uint32_t i = 0; i < n * n; ++i) { A[i] = (__fp16)(none && roll() & 64 ? 0 : (float)(roll() % 200) * 0.01f - 1); B[i] = (__fp16)((float)(roll() % 200) * 0.01f - 1); C[i] = (__fp16)777; }
        uint32_t size[4] = {n, n, n, flags};
        x1e_npu_arg_t g[4] = {{size, sizeof size, 0, 0}, {NULL, bytes, a.buf_id, 0}, {NULL, bytes, b.buf_id, 0}, {NULL, bytes, c.buf_id, 0}};
        const double from = now();
        rc = x1e_npu_invoke(s, module, X1E_NPU_SCALARS_MAKE(X1E_NPU_SKEL_METHOD_GEMM_FP16, 3u, 1u), g, 15000);
        spent += now() - from;
        memset(want, 0, (size_t)n * n * 4);
        for (uint32_t i = 0; i < n; ++i) for (uint32_t j = 0; j < n; ++j) { const float x = (float)A[i * n + j]; for (uint32_t l = 0; l < n; ++l) want[i * n + l] += x * (float)B[j * n + l]; }
        for (uint32_t i = 0; i < n * n; ++i) { const double d = fabs((double)(float)C[i] - want[i]); if (!(d <= worst)) worst = d; wrong += !(d < 0.25); }
    }
    printf("  %ux%u, %d times: rc=%d, %d wrong numbers, largest error %.4f, %.3f ms each, %.1f GFLOPS\n", n, n, rounds, rc, wrong, worst, spent / rounds, 2.0 * n * n * n * rounds / spent / 1e6);
    free(want);
    x1e_npu_free(s, &a); x1e_npu_free(s, &b); x1e_npu_free(s, &c);
    return rc || wrong ? -1 : 0;
}

// ROWS x K numbers by N x K weights of four bits, 32 of them with one scale (ggml's Q4_0).
static int fourBits(x1e_npu_session_t *s, uint32_t module, uint32_t rows, uint32_t N, uint32_t K)
{
    typedef struct __attribute__((packed)) { __fp16 scale; uint8_t two[16]; } Block;
    const size_t inBytes = (size_t)rows * K * 4, blocks = (size_t)N * (K / 32), outBytes = (size_t)rows * N * 4;
    x1e_npu_buf_t a, b, c;
    if (x1e_npu_alloc(s, inBytes, 0, &a) || x1e_npu_alloc(s, blocks * sizeof(Block), 0, &b) || x1e_npu_alloc(s, outBytes, 0, &c)) { printf("  no memory\n"); return -1; }
    float *A = a.cpu_ptr, *C = c.cpu_ptr, worst = 0;
    Block *B = b.cpu_ptr;
    for (size_t i = 0; i < (size_t)rows * K; ++i) A[i] = (float)((int)(roll() % 100) - 50) * 0.02f;
    for (size_t i = 0; i < blocks; ++i) { B[i].scale = (__fp16)(0.01f * (float)(i % 7 + 1)); for (int j = 0; j < 16; ++j) B[i].two[j] = (uint8_t)roll(); }
    for (size_t i = 0; i < (size_t)rows * N; ++i) C[i] = 777;
    uint32_t size[4] = {rows, N, K, 0};
    x1e_npu_arg_t g[4] = {{size, sizeof size, 0, 0}, {NULL, inBytes, a.buf_id, 0}, {NULL, blocks * sizeof(Block), b.buf_id, 0}, {NULL, outBytes, c.buf_id, 0}};
    const double from = now();
    const int rc = x1e_npu_invoke(s, module, X1E_NPU_SCALARS_MAKE(X1E_NPU_SKEL_METHOD_GEMM_Q4_0, 3u, 1u), g, 15000);
    const double spent = now() - from;
    int wrong = 0;
    for (uint32_t i = 0; i < rows; ++i) for (uint32_t n = 0; n < N; ++n) {
        double want = 0;
        for (uint32_t k = 0; k < K; ++k) { const Block *w = &B[(size_t)n * (K / 32) + k / 32]; const uint8_t two = w->two[k & 15]; want += (double)A[(size_t)i * K + k] * ((k & 16 ? two >> 4 : two & 15) - 8) * (double)(float)w->scale; }
        const float d = fabsf(C[(size_t)i * N + n] - (float)want);
        if (!(d <= worst)) worst = d;
        wrong += !(d < 0.01f);
    }
    printf("  %u x %u by %u weights: rc=%d, %d wrong numbers, largest error %.5f, %.3f ms\n", rows, K, N, rc, wrong, worst, spent);
    x1e_npu_free(s, &a); x1e_npu_free(s, &b); x1e_npu_free(s, &c);
    return rc || wrong ? -1 : 0;
}

// Whether the driver leaves the caches alone.
static int coherent(x1e_npu_session_t *s, int yes)
{
    const void *key = CFSTR("Coherent"), *value = yes ? kCFBooleanTrue : kCFBooleanFalse;
    CFDictionaryRef d = CFDictionaryCreate(NULL, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const kern_return_t kr = IOConnectSetCFProperties(s->conn, d);
    CFRelease(d);
    if (kr) printf("  coherent %d: %#x\n", yes, kr);
    return kr;
}

#define STEP(...) do { printf(__VA_ARGS__); printf("\n"); } while (0)
int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    setenv("X1E_NPU_DAEMON", "0", 1);
    if (geteuid()) { printf("as root\n"); return 1; }
    x1e_npu_session_t *s = NULL;
    x1e_npu_info_t info;
    STEP("1 a program on the NPU");
    double from = now();
    int rc = x1e_npu_open(&s, 1);
    if (rc || !s || x1e_npu_get_info(s, &info)) { printf("  rc=%d (%#x)\nSTOP at 1\n", rc, (unsigned)rc); return 1; }
    printf("  made in %.1f ms: session %u, streams %#x, bank %u, number %d\n", now() - from, info.cb_reg, info.sid, info.smmu_bank, info.client_id);
    (void)x1e_npu_perf_vote(s, 1, 0);
    uint32_t module = 0;
    char error[128] = {0};
    from = now();
    rc = x1e_npu_module_open(s, "file:///libx1e_npu_skel.so?x1e_npu_skel_handle_invoke&_modver=1.0", &module, error, sizeof error);
    printf("  module: rc=%d handle=%#x in %.1f ms %s\n", rc, module, now() - from, error);
    if (rc || !module) { printf("STOP at 1\n"); x1e_npu_close(s); return 1; }

    int at = 2;
    do {
        STEP("2 small calls");
        if (coherent(s, 0)) break;
        const double t = small(s, module, 1000);
        if (t < 0) break;
        printf("  1000 right, %.1f microseconds each\n", t);
        at = 3;
        STEP("3 what the module finds");
        uint32_t i[10] = {0};
        x1e_npu_arg_t a = {i, sizeof i, 0, 0};
        if ((rc = x1e_npu_invoke(s, module, X1E_NPU_SCALARS_MAKE(X1E_NPU_SKEL_METHOD_SYS_INFO, 0u, 1u), &a, 5000))) { printf("  rc=%d\n", rc); break; }
        printf("  vector units %u, fast memory %u KiB, matrix unit %#x (lock %d), %u MHz, notes %#x\n", i[1], i[4], i[5], (int)i[6], i[7], i[3]);
        at = 4;
        STEP("4 the vector units");
        if (multiply(s, module, 64, X1E_NPU_GEMM_FLAG_FORCE_HVX, 100) || multiply(s, module, 256, X1E_NPU_GEMM_FLAG_FORCE_HVX, 10)) break;
        at = 5;
        STEP("5 weights of four bits");
        if (fourBits(s, module, 1, 256, 2048) || fourBits(s, module, 6, 256, 512)) break;
        at = 6;
        STEP("6 the matrix unit");
        // Without it the module takes the vector units and says nothing, so its own word is asked for.
        if (!(i[5] & 2)) { printf("  not to be had: %d. Another program may have it.\n", (int)i[6]); break; }
        if (multiply(s, module, 64, X1E_NPU_GEMM_FLAG_FORCE_HMX, 100) || multiply(s, module, 512, X1E_NPU_GEMM_FLAG_FORCE_HMX, 10) || multiply(s, module, 1024, X1E_NPU_GEMM_FLAG_FORCE_HMX, 4)) break;
        at = 7;
        STEP("7 coherent");
        if (coherent(s, 1)) break;
        const double u = small(s, module, 1000);
        if (u < 0) break;
        printf("  1000 right, %.1f microseconds each\n", u);
        if (multiply(s, module, 64, X1E_NPU_GEMM_FLAG_FORCE_HVX, 200) || multiply(s, module, 512, X1E_NPU_GEMM_FLAG_FORCE_HMX, 20)) break;
        at = 0;
    } while (0);
    (void)x1e_npu_perf_vote(s, 0, 0);
    x1e_npu_close(s);
    if (at) printf("STOP at %d\n", at); else printf("PASS\n");
    return at != 0;
}

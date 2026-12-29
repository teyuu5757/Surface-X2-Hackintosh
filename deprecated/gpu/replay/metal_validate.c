// SPDX-License-Identifier: MIT
// Mac build tool. Use Snapintosh's actual ABI 1 staging, relocation, register
// allowlist and BR/BV ring builder. Never call the monitor or map hardware.
#include <stdio.h>
#include <stdint.h>
#include "adreno-ib-command.h"
// Specialize the *host* address bounds before compiling the validator.
// The callback below admits only the three exact Surface allocations.
#undef ADRENO_WINDOW_BASE
#define ADRENO_WINDOW_BASE 0x10000000UL
#include "adreno-ib-command.c"
#include "adreno-ib.h"

static struct adreno_ib_tables tables;
static struct adreno_ib_work work;
static _Alignas(64) uint8_t arena[ADRENO_IB_ARENA_BYTES];
static struct adreno_ib_reloc records[16];
static uint16_t indices[16];
static uint8_t used[16];
static uint64_t targets[ADRENO_IB_TARGET_WORDS];

static int resolve(void *ctx, uint32_t id, unsigned access, uint64_t off, uint64_t len, uint64_t *va)
{
#if defined(M7_LAYER)
    uint64_t base=0x10060000+32768*(*(unsigned *)ctx);
    if (off) return -1;
    if (id==1 && (access==1 || access==3) && len==22118400) *va=0x12800000;
    else if (id==2 && access==3 && len==4096) *va=0x10080000;
    else if (id==3 && access==3 && len==22118400) *va=0x11000000;
    else if (id==4 && access==1 && len==768) *va=base+0x6000;
    else if (id==5 && access==1 && len==4864) *va=base+0x6800;
    else return -1;
#elif defined(M7_PROGRAM)
    // Layer.metal's resources, in a slot with room for the longer code.
    uint64_t base=0x10090000+49152*(*(unsigned *)ctx);
    if (off) return -1;
    if (id==1 && (access==1 || access==3) && len==22118400) *va=0x12800000;
    else if (id==2 && access==3 && len==4096) *va=0x10080000;
    else if (id==3 && access==3 && len==22118400) *va=0x11000000;
    else if (id==4 && access==1 && len==512) *va=base+0x6000;
    else if (id==5 && access==1 && len==11776) *va=base+0x8000;
    else return -1;
#elif defined(M7_WINDOW)
    unsigned i=*(unsigned *)ctx;
    uint64_t base=0x10048000+32768*i;
    // One read-only imported plane, our private result or a fenced scanout
    // slot, three immutable indices, and the two pinned X2-85 programs.
    if (id==1 && access && access<=3 && !off && len==22118400)
        *va=i==0 ? 0x12800000:i==1 ? 0x15800000:0x17000000;
    // SnapMetal ABI tags device buffers RW even for const. Only the exact
    // reviewed fragment program is packed. The imported PTE stays read-only.
    else if (id==2 && access==3 && !off && len==22118400) *va=0x19000000;
    else if (id==3 && access==1 && !off && len==6) *va=base+0x7800;
    else if (id==4 && access==1 && ((!off && len==768) || (off==384 && len==384)))
        *va=base+0x6000+off;
    else if (id==5 && access==1 && !off && len==512) *va=base+0x7000;
    else return -1;
#else
    (void)ctx;
    if (id == 1 && access && access <= 3 && !off && len == 16384) *va = 0x1003d000;
    else if (id == 2 && access == 1 && ((!off && len == 768) || (off == 384 && len == 384)))
        *va = 0x1002e000 + off;
    else if (id == 3 && access == 1 && !off && len == 256) *va = 0x1002f000;
    else return -1;
#endif
    return 0;
}

#define CHECK(call) do { int err = (call); if (err) { \
    fprintf(stderr, "%s refused %d at %u\n", #call, err, work.error_at); return 1; } } while (0)
int main(void)
{
#if defined(M7_LAYER) || defined(M7_PROGRAM)
    _Alignas(64) uint8_t command[5368];
#elif defined(M7_WINDOW)
    _Alignas(64) uint8_t command[5304];
#else
    _Alignas(64) uint8_t command[4824];
#endif
    uint32_t words[ADRENO_IB_RING_WORDS];
    if (fread(command, 1, sizeof command, stdin) != sizeof command || fgetc(stdin) != EOF) return 2;
    CHECK(adreno_ib_tables_init(&tables));
#if defined(M7_LAYER) || defined(M7_PROGRAM)
#if defined(M7_LAYER)
    unsigned i=M7_LAYER;
    const unsigned size=994;
    uint64_t base=0x10060000+32768*i;
#else
    unsigned i=M7_PROGRAM;
    const unsigned size=996; // two more interpolated inputs
    uint64_t base=0x10090000+49152*i;
#endif
    if (i>3) return 3;
    CHECK(adreno_ib_work_init(&work,&tables,arena,base,sizeof arena,records,indices,used,16,targets));
    CHECK(adreno_ib_stage(&work,command,sizeof command-8));
    if (work.command.ib_dwords!=size || work.command.reloc_count!=16 ||
        work.command.data_bytes!=768 || work.package_bytes!=4800 || work.package_gpu!=base+16384) return 3;
    CHECK(adreno_ib_relocate(&work,resolve,&i));
    CHECK(adreno_ib_validate(&work));
    unsigned n=adreno_ib_ring_words(words,work.package_gpu,size,0x1003b040,0x1003b0c0,0x5ab11ead);
    if (n!=35 || fwrite(work.package,1,4800,stdout)!=4800 || fwrite(words,4,n,stdout)!=n) return 4;
    return fflush(stdout)!=0;
#elif defined(M7_WINDOW)
    for (unsigned i=0;i<3;i++) {
        const uint64_t base=0x10048000+32768*i;
        CHECK(adreno_ib_work_init(&work,&tables,arena,base,sizeof arena,records,indices,used,16,targets));
        CHECK(adreno_ib_stage(&work,command,sizeof command-8));
        if (work.command.ib_dwords!=1084 || work.command.reloc_count!=16 ||
            work.command.data_bytes!=384 || work.package_bytes!=4736 || work.package_gpu!=base+16384) return 3;
        CHECK(adreno_ib_relocate(&work,resolve,&i));
        CHECK(adreno_ib_validate(&work));
        unsigned n=adreno_ib_ring_words(words,work.package_gpu,1084,0x1003b040,0x1003b0c0,0x5ab11ead);
        if (n!=35 || fwrite(work.package,1,4736,stdout)!=4736 || fwrite(words,4,n,stdout)!=n) return 4;
    }
    return fflush(stdout)!=0;
#else
    CHECK(adreno_ib_work_init(&work, &tables, arena, 0x10028000, sizeof arena,
                              records, indices, used, 13, targets));
    CHECK(adreno_ib_stage(&work, command, sizeof command - 8));
    if (work.command.ib_dwords != 1080 || work.command.reloc_count != 13 ||
        work.command.data_bytes || work.package_gpu != 0x1002c000) return 3;
    CHECK(adreno_ib_relocate(&work, resolve, NULL));
    CHECK(adreno_ib_validate(&work));
    unsigned n = adreno_ib_ring_words(words, work.package_gpu, work.command.ib_dwords,
                                      0x1003b040, 0x1003b0c0, 0x5ab11ead);
    if (n != 35 || fwrite(work.package, 4, 1080, stdout) != 1080 ||
        fwrite(words, 4, n, stdout) != n || fflush(stdout)) return 4;
    return 0;
#endif
}

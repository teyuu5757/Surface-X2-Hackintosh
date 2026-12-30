// SPDX-License-Identifier: MIT
// What the GPU's registers get before a program may use it, beside what turnip/ writes for its rings.
//
// clientRegs is generated from Snapintosh's compat/adreno-recover-table.h (940eeb9, MIT), the hw_init of the X2 family: the
// texture filter's weights, the shader processor, then BR's and BV's settings. All of it has read back on the Surface since rc7.
// Linux's list for this GPU (a8xx_catalog.c, x285_nonctxt_regs) was compared with it register by register for 27.3-0.0.23.
#pragma once
#include "GpuMemory.h"

namespace m7 {
// Six CCUs, three active slices. The position and attribute buffers of Gen8.2 are at the top of the GMEM. Colour and depth
// offsets are in units of 4 KiB.
constexpr unsigned gmemBytes=3*5376*1024;
constexpr unsigned colorBase=gmemBytes-6*(32+128+64+128)*1024;
constexpr unsigned depthBase=colorBase-6*192*1024;
constexpr unsigned cacheControl=(3u<<30)|((depthBase/page)<<16)|(colorBase/page);
constexpr unsigned gmemLimit=(gmemBytes/page)<<16;
static_assert(colorBase%page==0 && depthBase%page==0 && depthBase<colorBase);
static_assert(colorBase+6*128*1024<=gmemBytes && gmemLimit==0x0fc00000);

// How tiled and compressed surfaces are laid out, as Linux's a8xx_set_ubwc_config() derives it for this platform ("qcom,glymur"
// in drivers/soc/qcom/ubwc_config.c: UBWC 5.0, bank swizzle levels 2 and 3 disabled, highest bank bit 16). Read as a
// specification. The driver in the programs is told the same (turnip::Setup): until rc19 the registers were left as they
// reset, and every icon of the Dock came out in displaced blocks.
namespace layout {
constexpr unsigned highestBankBit=16, hbb=highestBankBit-13, hbbHigh=hbb>>2, hbbLow=hbb&3;
constexpr unsigned level2Off=1, level3Off=1;        // UBWC_FLAG_DISABLE_SWIZZLE_LVL2 | LVL3
constexpr unsigned versionTag=4;                    // UBWC 5.0
constexpr unsigned predictor565=1, amsbc=1, flagPredictor=2;
constexpr unsigned gras=hbb<<5|level3Off<<4|level2Off<<3;
constexpr unsigned colorCache=level3Off<<5|level2Off<<4|hbbHigh<<3|hbbLow<<1;
constexpr unsigned compressor=versionTag<<15|predictor565<<2|amsbc<<1;
constexpr unsigned shader=level3Off<<13|level2Off<<12|hbbHigh<<10|flagPredictor<<4|hbbLow<<1;
constexpr unsigned texture=level3Off<<7|level2Off<<6|hbbHigh<<4|hbbLow<<1;
static_assert(gras==0x78 && colorCache==0x36 && compressor==0x20006 && shader==0x3026 && texture==0xc6);
}

struct Reg { unsigned pipe, reg, value; };          // PIPE: 0 all, 1 BR, 2 BV
constexpr Reg clientRegs[]={
    {0,0xb606,0x00000000}, {0,0xb607,0x3fe05ff4}, {0,0xb608,0x3fa0ebee}, {0,0xb609,0x3f5193ed},
    {0,0xb60a,0x3f0243f0}, {0,0xb60b,0x00000000}, {0,0xb60c,0x3fd093e8}, {0,0xb60d,0x3f4133dc},
    {0,0xb60e,0x3ea1dfdb}, {0,0xb60f,0x3e0283e0}, {0,0xb610,0x0000ac2b}, {0,0xb611,0x0000f01d},
    {0,0xb612,0x00114412}, {0,0xb613,0x0021980a}, {0,0xb614,0x0051ec05}, {0,0xb615,0x0000380e},
    {0,0xb616,0x3ff09001}, {0,0xb617,0x3fc10bfa}, {0,0xb618,0x3f9193f7}, {0,0xb619,0x3f7227f7},
    {0,0xae09,0x00820800}, {0,0xae0a,0x00300000}, {0,0xae74,0x80000000}, {0,0xae6b,0x00000080},
    {0,0xae6d,0x0001ff00}, {1,0x9e0a,0x00000001}, {1,0x9e0d,0x10010000}, {1,0x9e64,0x00000002},
    {1,0x9e50,0x00000003}, {1,0x9f20,0x00000200}, {1,0x9e22,0x00500000}, {1,0x9e23,0x00500050},
    {1,0xa600,0x00008000}, {1,0xa639,0x00500050}, {1,0xa63a,0x00600060}, {1,0xa63b,0x00200020},
    {1,0xa63c,0x00000020}, {1,0x9741,0x00000001}, {2,0x8702,0x00000800}, {2,0x8600,0x00200000},
    {2,0x9e0a,0x00000001}, {2,0x9e0d,0x10010000}, {2,0x9e64,0x00000002}, {2,0x9e50,0x00000003},
    {2,0x9f20,0x00000200}, {2,0x9e22,0x00500000}, {2,0x9e23,0x00500050}, {2,0xa600,0x00008000},
    {2,0xa639,0x00500050}, {2,0xa63a,0x00600060}, {2,0xa63b,0x00200020}, {2,0xa63c,0x00000020},
    {2,0x9741,0x00000001}
};
static_assert(sizeof(clientRegs)/sizeof(Reg)==53);
// CP_APRIV_CNTL: what the CP does with privilege. rc7 reset the machine with all of it on a CP that had started. It belongs before the CP's
// start, and turnip::Setup::privilege says how much is written there.
constexpr Reg privilegedRegs[]={
    {1,0x084d,0x0000006f}, {2,0x084d,0x0000000f}
};
// RBPRIVLEVEL alone: the packets on the ring itself, not those of programs. The CP's microcode obeys CP_ME_INIT only with it, and it gives the
// other pipes what it finds for BR. It sets this very bit for a while in every switch of rings, which the Surface has seen at each start since
// 27.3-0.0.17 (measured: no harm). Fetching the ring and the microcode stays as it was.
constexpr Reg ringLevelRegs[]={{1,0x084d,0x00000004}};
constexpr Reg layoutRegs[]={
    {2,0x8700,layout::gras}, {1,0x8700,layout::gras},   // GRAS_NC_MODE_CNTL, BV and BR
    {1,0x8e08,layout::colorCache},                      // RB_CCU_NC_MODE_CNTL
    {1,0x8f00,layout::compressor},                      // RB_CMP_NC_MODE_CNTL
    {0,0xae02,layout::shader},                          // SP_NC_MODE_CNTL
    {0,0xb604,layout::texture}   // TPL1_NC_MODE_CNTL
};
// 27.3-0.0.18: what Linux writes besides (x285_nonctxt_regs, and RBBM_PERFCTR_CNTL in a8xx_hw_init): the streams of LPAC, the
// bus's priorities, a clock gate's delay, the performance counters.
constexpr Reg linuxRegs[]={{0,0x814,0x101}, {0,0x8,0x22122212}, {0,0x9d,0x40}, {0,0x460,1}, {0,0x500,1}, {0,0xae0f,0x3f}};
} // namespace m7

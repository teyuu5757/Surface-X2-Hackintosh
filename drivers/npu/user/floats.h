// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// For upstream's module (npu_skel.c) on V81: between two steps every sum is an ordinary float, never the vector units' inner format, qf32.
//
// On V81 a qf32 has more bits in a register than in memory: the exponent of a product that is zero lies below what 8 bits hold. Whenever the
// compiler puts such a value aside, it comes back 2^256 times as large. Measured on the X2 (27.3-0.4.4): every product by 4-bit weights was
// wrong by a multiple of 2^106 = 2^(-150 + 256), while the same sum kept in registers or in ordinary floats was right. Fourteen functions of the
// module put qf32 aside, so all of them are changed here at once: a step is made in qf32 and turned back at once. build.sh looks whether the
// compiler has kept to it (floats.py).
//
// The instructions that need no qf32 at all ("IEEE", v0.sf = vadd(v1.sf,v2.sf)), which Qualcomm's own code takes from V79 on, are no way out: made
// by this clang for V79, all their results were 0 on the X2 (measured; why is not known).
// Included before npu_skel.c; upstream's text stays as it is.
#pragma once
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#define STEP static inline __attribute__((always_inline))
// A step begins and ends in its place: without this the compiler may do its first half early or its second half late, and put the sum aside meanwhile.
STEP HVX_Vector floats_now(HVX_Vector v) { __asm__ volatile("" : "+v"(v)); return v; }
STEP HVX_Vector floats_add(HVX_Vector a, HVX_Vector b) { return floats_now(Q6_Vsf_equals_Vqf32(Q6_Vqf32_vadd_VsfVsf(floats_now(a), b))); }
STEP HVX_Vector floats_sub(HVX_Vector a, HVX_Vector b) { return floats_now(Q6_Vsf_equals_Vqf32(Q6_Vqf32_vsub_VsfVsf(floats_now(a), b))); }
STEP HVX_Vector floats_mpy(HVX_Vector a, HVX_Vector b) { return floats_now(Q6_Vsf_equals_Vqf32(Q6_Vqf32_vmpy_VsfVsf(floats_now(a), b))); }
// 64 short floats by 64: the products of the even places in the low half, those of the odd ones in the high half.
STEP HVX_VectorPair floats_mpy_hf(HVX_Vector a, HVX_Vector b)
{
    const HVX_VectorPair w = Q6_Wqf32_vmpy_VhfVhf(floats_now(a), b);
    const HVX_Vector odd = floats_now(Q6_Vsf_equals_Vqf32(Q6_V_hi_W(w)));
    return Q6_W_vcombine_VV(odd, floats_now(Q6_Vsf_equals_Vqf32(Q6_V_lo_W(w))));
}
// And back to 64 short ones.
STEP HVX_Vector floats_to_hf(HVX_VectorPair w)
{
    const HVX_Vector none = Q6_V_vzero();
    return floats_now(Q6_Vhf_equals_Wqf32(Q6_W_vcombine_VV(Q6_Vqf32_vadd_VsfVsf(floats_now(Q6_V_hi_W(w)), none), Q6_Vqf32_vadd_VsfVsf(floats_now(Q6_V_lo_W(w)), none))));
}
#undef STEP
#undef Q6_Vqf32_vadd_VsfVsf
#undef Q6_Vqf32_vadd_Vqf32Vsf
#undef Q6_Vqf32_vadd_Vqf32Vqf32
#undef Q6_Vqf32_vsub_VsfVsf
#undef Q6_Vqf32_vsub_Vqf32Vsf
#undef Q6_Vqf32_vsub_Vqf32Vqf32
#undef Q6_Vqf32_vmpy_VsfVsf
#undef Q6_Vqf32_vmpy_Vqf32Vqf32
#undef Q6_Wqf32_vmpy_VhfVhf
#undef Q6_Vsf_equals_Vqf32
#undef Q6_Vhf_equals_Wqf32
#define Q6_Vqf32_vadd_VsfVsf floats_add
#define Q6_Vqf32_vadd_Vqf32Vsf floats_add
#define Q6_Vqf32_vadd_Vqf32Vqf32 floats_add
#define Q6_Vqf32_vsub_VsfVsf floats_sub
#define Q6_Vqf32_vsub_Vqf32Vsf floats_sub
#define Q6_Vqf32_vsub_Vqf32Vqf32 floats_sub
#define Q6_Vqf32_vmpy_VsfVsf floats_mpy
#define Q6_Vqf32_vmpy_Vqf32Vqf32 floats_mpy
#define Q6_Wqf32_vmpy_VhfVhf floats_mpy_hf
#define Q6_Vsf_equals_Vqf32(v) (v)
#define Q6_Vhf_equals_Wqf32(w) floats_to_hf(w)

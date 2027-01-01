// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The shaders of copies.mm.
#include <metal_stdlib>
using namespace metal;
struct D { float4 rect; float2 size; int2 origin; float4 color; };
struct V { float4 at [[position]]; float2 uv; };
vertex V vs(uint i [[vertex_id]], constant D &d [[buffer(0)]]) { float2 c=float2(i&1,i>>1); float2 p=d.rect.xy+c*d.rect.zw; V v; v.at=float4(p/d.size*float2(2,-2)+float2(-1,1),0,1); v.uv=c; return v; }
fragment float4 samp(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s,v.uv); }
fragment float4 fetch(V v [[stage_in]], float4 dst [[color(0)]], constant D &d [[buffer(0)]]) { return dst*0.5+d.color*0.5; }
fragment float4 fill(V v [[stage_in]], constant D &d [[buffer(0)]]) { return d.color; }

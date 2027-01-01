// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface Gen8 lowering target. Uniforms and six gathered vertices are
// data only. Nothing from the caller can select code or address a GPU VA.
#include <metal_stdlib>
using namespace metal;
struct Vary { float4 pos [[position]]; float4 value; };
vertex Vary vs(uint i [[vertex_id]], device const float4 *p [[buffer(0)]]) {
    float4 v=p[8+2*i];
    float4 c=p[0]*v.x+p[1]*v.y+p[2]*v.z+p[3]*v.w;
    c.xy=c.xy*p[4].xy+c.w*p[4].zw;
    return {c,p[9+2*i]};
}
static float4 texel(device const uint *img,int2 xy,int2 size,bool wide) {
    uint2 t=uint2(clamp(xy,int2(0),size-1));
    uint i=t.y*uint(size.x)+t.x;
    if (wide) {
        uint j=2*min(i,2764799u);
        return float4(as_type<half4>(uint2(img[j],img[j+1])));
    }
    uint q=img[min(i,5529599u)];
    return float4((q>>16)&255,(q>>8)&255,q&255,q>>24)*(1.0f/255.0f);
}
fragment float4 fs(Vary v [[stage_in]],device const float4 *p [[buffer(0)]],
                   device const uint *img [[buffer(1)]]) {
    if (any(v.pos.xy<p[5].xy) || any(v.pos.xy>=p[5].zw)) discard_fragment();
    float4 a=v.value;
    if (p[6].z>0) {
        int2 size=clamp(int2(p[6].xy),int2(1),int2(4096));
        // The SkyLight alpha mask uses an unnormalized nearest sampler
        // with a transparent border. The host already normalized the UVs.
        bool outside=p[28].y!=0 && (any(a.xy<0.0f) || any(a.xy>=1.0f));
        float2 xy=clamp(a.xy,0.0f,1.0f)*float2(size);
        bool wide=p[6].w==2;
        if (p[6].z==1) a=texel(img,int2(xy),size,wide);
        else {
            float2 r=xy-0.5f;
            int2 b=int2(floor(r));
            float2 t=fract(r);
            a=mix(mix(texel(img,b,size,wide),texel(img,b+int2(1,0),size,wide),t.x),
                  mix(texel(img,b+int2(0,1),size,wide),texel(img,b+1,size,wide),t.x),t.y);
        }
        if (p[6].w==1) a=a.bgra;
        if (outside) a=float4(0.0f);
        // Scale linear RGB after sampling. Preserve alpha and negative
        // components until attachment conversion and blending.
        if (p[28].z!=0) a.rgb*=1.0f/max(1.0f,max(a.r,max(a.b,a.g)));
    }
    // Fixed upper bound. The AIR lowerer emits per-lane affine operations.
    for (uint i=0;i<4;i++) {
        if (p[7][i]==0) break;
        a=a*p[20+i*2]+p[21+i*2];
        if (p[7][i]==2) a=saturate(a);
    }
    if (p[28].x!=0) a=a.bgra;
    return a;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Bounded per-pixel arithmetic for the pipelines Layer.metal cannot express.
// The caller supplies operations, constants, vertices and texels as data. The
// loop count, registers and every index are limited here, so nothing from the
// caller can select code, address a GPU VA or keep the GPU busy.
#include <metal_stdlib>
using namespace metal;
struct Vary { float4 pos [[position]]; float4 a; float4 b; float4 c; };
vertex Vary vs(uint i [[vertex_id]], device const float4 *p [[buffer(0)]]) {
    device const float4 *v=p+16+4*i;
    float4 c=v[0];
    c.xy=c.xy*p[4].xy+c.w*p[4].zw;
    return {c,v[1],v[2],v[3]};
}
// Parameters, in float4: 0 textures, 4 viewport, 5 scissor, 6 origin of this
// band, 7 operation count | swap | result operand, 16 vertices, 40 constants
// (the first eight are never read), 104 operations. GpuMetal.h checks the
// layout and SurfaceProgram.h writes it.
//
// Texture: x first word, y width | height<<16, z wide | swap<<1,
// w linear | wrap s<<1 | wrap t<<3 | texel coordinates<<5.
// Wrap: 0 transparent border, 1 edge, 2 repeat, 3 mirror.
static float4 texel(device const uint *img,int2 xy,uint4 unit) {
    int2 size=max(int2(1),int2(unit.y&0xffff,unit.y>>16));
    bool2 inside=xy>=0 && xy<size;
    int2 wrap=int2(unit.w>>1&3,unit.w>>3&3);
    // sample() keeps repeated coordinates within one period of the image.
    int2 t=select(xy,xy+select(int2(0),size,xy<0)-select(int2(0),size,xy>=size),wrap==2);
    t=clamp(t,int2(0),size-1);
    uint i=uint(t.y)*uint(size.x)+uint(t.x);
    float4 c;
    if (unit.z&1) {
        uint j=min(unit.x+2*i,5529598u);
        c=float4(as_type<half4>(uint2(img[j],img[j+1])));
    } else {
        uint q=img[min(unit.x+i,5529599u)];
        c=float4((q>>16)&255,(q>>8)&255,q&255,q>>24)*(1.0f/255.0f);
    }
    if (unit.z&2) c=c.bgra;
    if (any(!inside && wrap==0)) c=float4(0.0f);
    return c;
}
static float4 sample(device const uint *img,float2 uv,uint4 unit) {
    float2 size=float2(unit.y&0xffff,unit.y>>16);
    float2 r=uv;
    if (!(unit.w&32)) {
        uint2 wrap=uint2(unit.w>>1&3,unit.w>>3&3);
        uv=select(uv,fract(uv),wrap==2);
        uv=select(uv,1.0f-abs(fract(uv*0.5f)*2.0f-1.0f),wrap==3);
        r=clamp(uv,-1.0f,2.0f)*size;
    }
    r=clamp(r,-2.0f,size+2.0f);
    if (!(unit.w&1)) return texel(img,int2(floor(r)),unit);
    r-=0.5f;
    int2 b=int2(floor(r));
    float2 t=r-floor(r);
    return mix(mix(texel(img,b,unit),texel(img,b+int2(1,0),unit),t.x),
               mix(texel(img,b+int2(0,1),unit),texel(img,b+1,unit),t.x),t.y);
}
// Registers are plain values. An indexed array would need private memory,
// which the fixed packet does not provide.
struct File { float4 r0,r1,r2,r3,r4,r5,r6,r7; };
static float4 load(thread const File &f,uint i) {
    const bool4 x=bool4(i&1),y=bool4(i&2),z=bool4(i&4);
    return select(select(select(f.r0,f.r1,x),select(f.r2,f.r3,x),y),
                  select(select(f.r4,f.r5,x),select(f.r6,f.r7,x),y),z);
}
// Operand: bits 0..5 register (0..7) or constant (8..63), 6..13 swizzle,
// 14 magnitude, 15 negate
static float4 operand(thread const File &f,device const float4 *k,uint x) {
    const uint i=x&63;
    float4 v=select(k[i],load(f,i),bool4(i<8));
    v=float4(v[x>>6&3],v[x>>8&3],v[x>>10&3],v[x>>12&3]);
    v=select(v,abs(v),bool4(x&0x4000));
    return select(v,-v,bool4(x&0x8000));
}
// Transfer function of one colour channel: a linear toe, then a power.
static float4 curve(float4 v,device const float4 *k) {
    const float4 x=abs(v);
    const float4 y=select(exp2(k[5]*log2(max(k[3]*x+k[4],0.0f)))+k[6],k[1]*x+k[2],x<k[0]);
    return select(y,-y,v<0.0f);
}
// A whole colour conversion, by far the most common work: 0..6 the decoding
// curve, 7..13 the encoding one, 14..16 matrix columns, 17 offset. 14.w is set
// for premultiplied colour, whose alpha is limited from below by 17.w.
static float4 match(float4 a,device const float4 *k) {
    const bool pre=k[14].w!=0.0f;
    if (pre) a.rgb*=1.0f/max(a.w,k[17].w);
    const float4 x=curve(a,k);
    float4 y=curve(k[14]*x.x+k[15]*x.y+k[16]*x.z+k[17],k+7);
    if (pre) y*=a.w;
    return float4(y.rgb,a.w);
}
fragment float4 fs(Vary v [[stage_in]],device const float4 *p [[buffer(0)]],
                   device const uint *img [[buffer(1)]]) {
    if (any(v.pos.xy<p[5].xy) || any(v.pos.xy>=p[5].zw)) discard_fragment();
    File f;
    f.r0=v.a;f.r1=v.b;f.r2=v.c;
    f.r3=float4(v.pos.xy+p[6].xy,0.0f,1.0f);
    f.r4=f.r5=f.r6=f.r7=float4(0.0f);
    device const float4 *k=p+40;
    device const uint2 *code=(device const uint2 *)(p+104);
    const uint count=min(as_type<uint>(p[7].x),192u);
    for (uint pc=0;pc<count;pc++) {
        // Word 0: operation 0..3 and 15, destination 4..6, write mask 8..11,
        // saturate 12, texture 13..14, operand c 16..31. Word 1: a, b.
        const uint2 w=code[pc];
        const float4 a=operand(f,k,w.y&0xffff),b=operand(f,k,w.y>>16),c=operand(f,k,w.x>>16);
        float4 d=a*b+c;
        switch ((w.x&15)|(w.x>>11&16)) {
            case 1:d=min(a,b);break;
            case 2:d=max(a,b);break;
            case 3:d=select(c,b,a!=0.0f);break;
            case 4:d=float4(a<b);break;
            case 5:d=float4(a<=b);break;
            case 6:d=float4(a==b);break;
            case 7:d=1.0f/a;break;
            case 8:d=sqrt(a);break;
            case 9:d=exp2(b*log2(a));break;
            case 10:d=floor(a);break;
            case 11:d=curve(a,k+min(w.x>>16&63,57u));break;
            case 12:d=dfdx(a);break;
            case 13:d=dfdy(a);break;
            case 14:d=sample(img,a.xy,as_type<uint4>(p[w.x>>13&3]))*b+c;break;
            case 15:d=log2(a);break;
            case 16:d=match(a,k+min(w.x>>16&63,46u));break;
            default:break;
        }
        if (w.x&0x1000) d=saturate(d);
        const uint to=w.x>>4&7;
        d=select(load(f,to),d,bool4(w.x&0x100,w.x&0x200,w.x&0x400,w.x&0x800));
        f.r0=select(f.r0,d,bool4(to==0));f.r1=select(f.r1,d,bool4(to==1));
        f.r2=select(f.r2,d,bool4(to==2));f.r3=select(f.r3,d,bool4(to==3));
        f.r4=select(f.r4,d,bool4(to==4));f.r5=select(f.r5,d,bool4(to==5));
        f.r6=select(f.r6,d,bool4(to==6));f.r7=select(f.r7,d,bool4(to==7));
    }
    const float4 color=operand(f,k,as_type<uint>(p[7].z));
    return p[7].y!=0 ? color.bgra:color;
}

// SPDX-License-Identifier: GPL-2.0-or-later
#include <metal_stdlib>
using namespace metal;
struct D { float4 rect; float2 size; int2 origin; float4 color; };
struct V { float4 at [[position]]; float2 uv; };
constant bool tint [[function_constant(0)]];
constant float gain [[function_constant(1)]];
vertex V vs(uint i [[vertex_id]], constant D &d [[buffer(0)]]) { float2 c=float2(i&1,i>>1); float2 p=d.rect.xy+c*d.rect.zw; V v; v.at=float4(p/d.size*float2(2,-2)+float2(-1,1),d.color.w>1?0.75:0.25,1); v.uv=c; return v; }
struct In { float2 p [[attribute(0)]]; float4 c [[attribute(1)]]; };
struct C { float4 at [[position]]; float4 c; float s [[point_size]]; };
vertex C vsin(In i [[stage_in]], uint n [[instance_id]]) { C o; o.at=float4(i.p+float2(n*0.3,0),0.5,1); o.c=i.c; o.s=4; return o; }
fragment float4 fsc(C c [[stage_in]]) { return c.c; }
fragment float4 fill(V v [[stage_in]], constant D &d [[buffer(0)]]) { return d.color; }
fragment float4 grad(V v [[stage_in]]) { return float4(v.uv,0.25,1); }
fragment float4 samp(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s,v.uv); }
fragment float4 left(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s,v.uv*float2(0.5,1)); }
fragment float4 lod(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s,v.uv,level(2)); }
fragment float4 fixed_samp(V v [[stage_in]], texture2d<float> t [[texture(0)]]) { constexpr sampler s(filter::linear,address::repeat); return t.sample(s,v.uv*2); }
fragment float4 fetch(V v [[stage_in]], float4 dst [[color(0)]], constant D &d [[buffer(0)]]) { return dst*0.5+d.color*0.5; }
fragment float4 special(V v [[stage_in]]) { float4 c=float4(v.uv,0,1); if (tint) c.b=1; return c*(is_function_constant_defined(gain) ? gain : 1.0); }
struct A { texture2d<float> t [[id(0)]]; sampler s [[id(1)]]; device float4 *b [[id(2)]]; float4 k [[id(3)]]; };
fragment float4 argued(V v [[stage_in]], constant A &a [[buffer(1)]]) { return a.t.sample(a.s,v.uv)*a.k+a.b[1]; }
fragment float4 msread(V v [[stage_in]], texture2d_ms<float> t [[texture(0)]]) { uint2 p=uint2(v.at.xy); return (t.read(p,0)+t.read(p,1)+t.read(p,2)+t.read(p,3))/4; }
fragment float4 depthread(V v [[stage_in]], depth2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return float4(t.sample(s,v.uv),0,0,1); }
fragment float4 cuberead(V v [[stage_in]], texturecube<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s,float3(v.uv*2-1,1)); }
fragment float4 arrayread(V v [[stage_in]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s,v.uv,uint(v.uv.x*3)); }
[[visible]] float4 paint_a(float2 uv) { return float4(uv,1,1); }
[[visible]] float4 paint_b(float2 uv) { return float4(1,uv,1); }
kernel void add(device const float *a [[buffer(0)]], device const float *b [[buffer(1)]], device float *c [[buffer(2)]], constant float &k [[buffer(3)]], uint i [[thread_position_in_grid]]) { c[i]=a[i]*k+b[i]; }
kernel void paint(texture2d<float,access::write> t [[texture(0)]], uint2 p [[thread_position_in_grid]]) { t.write(float4(p.x/64.0,p.y/64.0,0.5,1),p); }
kernel void invert(texture2d<float,access::read_write> t [[texture(0)]], uint2 p [[thread_position_in_grid]]) { float4 c=t.read(p); t.write(float4(1-c.rgb,c.a),p); }
kernel void sum(device const uint *a [[buffer(0)]], device atomic_uint *r [[buffer(1)]], threadgroup uint *l [[threadgroup(0)]], uint i [[thread_position_in_threadgroup]], uint g [[thread_position_in_grid]]) { l[i]=a[g]; threadgroup_barrier(mem_flags::mem_threadgroup); atomic_fetch_add_explicit(r,l[i],memory_order_relaxed); }
kernel void args(device uint *a [[buffer(0)]]) { a[0]=4; a[1]=2; a[2]=0; a[3]=0; a[4]=2; a[5]=1; a[6]=1; }

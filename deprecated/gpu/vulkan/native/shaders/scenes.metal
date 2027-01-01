// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The scenes of native_test.m in Metal: the same rectangles, texels and
// source-over as rect.vert, flat.frag and texel.frag. Pixels count from the
// top left, as there.
#include <metal_stdlib>
using namespace metal;

struct Draw { float4 rect; float2 size; int2 origin; float4 color; };
struct Corner { float4 position [[position]]; };

vertex Corner rect_vs(uint id [[vertex_id]], constant Draw &draw [[buffer(0)]]) {
    float2 corner = float2(id & 1, id >> 1);
    float2 pixel = mix(draw.rect.xy, draw.rect.zw, corner);
    float2 at = pixel / draw.size * 2.0 - 1.0;
    Corner out;
    out.position = float4(at.x, -at.y, 0.0, 1.0);
    return out;
}

fragment float4 flat_fs(Corner in [[stage_in]], constant Draw &draw [[buffer(0)]]) {
    return draw.color;
}

fragment float4 texel_fs(Corner in [[stage_in]], constant Draw &draw [[buffer(0)]], texture2d<float> image [[texture(0)]]) {
    return image.read(uint2(int2(in.position.xy) - draw.origin)) * draw.color;
}

// rc13. A depth for the rectangle, beside its other values.
struct Depth { float z; };

vertex Corner deep_vs(uint id [[vertex_id]], constant Draw &draw [[buffer(0)]], constant Depth &depth [[buffer(1)]]) {
    float2 corner = float2(id & 1, id >> 1);
    float2 pixel = mix(draw.rect.xy, draw.rect.zw, corner);
    float2 at = pixel / draw.size * 2.0 - 1.0;
    Corner out;
    out.position = float4(at.x, -at.y, depth.z, 1.0);
    return out;
}

// The whole image stretched over the rectangle, filtered.
fragment float4 scaled_fs(Corner in [[stage_in]], constant Draw &draw [[buffer(0)]], texture2d<float> image [[texture(0)]],
                          sampler filter [[sampler(0)]]) {
    float2 uv = (in.position.xy - float2(draw.origin)) / (draw.rect.zw - draw.rect.xy);
    return image.sample(filter, uv) * draw.color;
}

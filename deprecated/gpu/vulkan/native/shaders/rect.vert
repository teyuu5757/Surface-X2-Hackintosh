#version 450
// SPDX-License-Identifier: BSD-2-Clause-Patent
// A rectangle in pixels, as two triangles of a strip. Its corners are whole
// pixels, so every rasterizer covers the same pixel centres.
layout(push_constant) uniform Draw { vec4 rect; vec2 size; ivec2 origin; vec4 color; } draw;
void main() {
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    vec2 pixel = mix(draw.rect.xy, draw.rect.zw, corner);
    gl_Position = vec4(pixel / draw.size * 2.0 - 1.0, 0.0, 1.0);
}

#version 450
// SPDX-License-Identifier: BSD-2-Clause-Patent
// One texel for one pixel, fetched by its whole coordinates: no filtering and
// no interpolated value takes part in the result.
layout(push_constant) uniform Draw { vec4 rect; vec2 size; ivec2 origin; vec4 color; } draw;
layout(set=0, binding=0) uniform sampler2D image;
layout(location=0) out vec4 color;
void main() { color = texelFetch(image, ivec2(gl_FragCoord.xy) - draw.origin, 0) * draw.color; }

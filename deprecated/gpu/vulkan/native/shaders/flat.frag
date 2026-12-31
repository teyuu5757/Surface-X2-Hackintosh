#version 450
// SPDX-License-Identifier: BSD-2-Clause-Patent
layout(push_constant) uniform Draw { vec4 rect; vec2 size; ivec2 origin; vec4 color; } draw;
layout(location=0) out vec4 color;
void main() { color = draw.color; }

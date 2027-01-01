#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""kernels.py COUNT SEED FOLDER: the kernels for gpubuffers.mm, in FOLDER/kernels.metal, and what it has to know of them, in FOLDER/list.txt.

They read two buffers in every way a program may, and mix what they find into whole numbers, so that any GPU has to come to the same result."""
import random, sys
from pathlib import Path
count, seed, folder = int(sys.argv[1]), int(sys.argv[2]), Path(sys.argv[3])
folder.mkdir(parents=True, exist_ok=True)
sys.stdout = open(folder / 'kernels.metal', 'w')
R = random.Random(seed)
# type, bytes, alignment, how its bits become a uint
T = {'uint': (4, 4, 'v'), 'int': (4, 4, 'uint(v)'), 'float': (4, 4, 'as_type<uint>(v)'), 'ushort': (2, 2, 'uint(v)'), 'short': (2, 2, 'uint(int(v))'), 'half': (2, 2, 'uint(as_type<ushort>(v))'),
     'uchar': (1, 1, 'uint(v)'), 'char': (1, 1, 'uint(int(v))'), 'uint2': (8, 8, 'v.x * 3 + v.y'), 'uint3': (16, 16, 'v.x * 3 + v.y * 5 + v.z'), 'uint4': (16, 16, 'v.x * 3 + v.y * 5 + v.z * 7 + v.w'),
     'packed_uint3': (12, 4, 'v[0] * 3 + v[1] * 5 + v[2]'), 'ushort2': (4, 4, 'uint(v.x) * 3 + v.y'), 'ushort4': (8, 8, 'uint(v.x) * 3 + uint(v.y) * 5 + uint(v.z) * 7 + v.w'), 'half4': (8, 8, 'as_type<uint2>(v).x * 3 + as_type<uint2>(v).y'),
     'float2': (8, 8, 'as_type<uint2>(v).x * 3 + as_type<uint2>(v).y'), 'float4': (16, 16, 'as_type<uint4>(v).x * 3 + as_type<uint4>(v).y * 5 + as_type<uint4>(v).z * 7 + as_type<uint4>(v).w'),
     'uchar4': (4, 4, 'as_type<uint>(v)'), 'uchar3': (4, 4, 'uint(v.x) * 3 + uint(v.y) * 5 + v.z'), 'char4': (4, 4, 'uint(int(v.x)) * 3 + uint(int(v.y)) * 5 + uint(int(v.z)) * 7 + uint(int(v.w))'), 'uchar2': (2, 2, 'uint(as_type<ushort>(v))'), 'ulong': (8, 8, 'uint(v) * 3 + uint(v >> 32)'), 'S': (32, 16, 'v.a.x * 3 + v.b * 5 + uint(v.c) * 7 + v.d'),
     'packed_ushort3': (6, 2, 'uint(v[0]) * 3 + uint(v[1]) * 5 + v[2]'), 'packed_float3': (12, 4, 'as_type<uint>(v[0]) * 3 + as_type<uint>(v[1]) * 5 + as_type<uint>(v[2])'), 'packed_uchar3': (3, 1, 'uint(v[0]) * 3 + uint(v[1]) * 5 + v[2]'),
     'F': (20, 4, 'v.a[0] * 3 + v.a[2] * 5 + v.b * 7 + v.c'), 'G': (10, 2, 'uint(v.a) * 3 + uint(v.b[1]) * 5 + v.b[3]'), 'H': (48, 16, 'v.a[1].y * 3 + as_type<uint>(v.b.z) * 5 + v.c[2]')}
print('''#include <metal_stdlib>
using namespace metal;
struct P { uint mask[2]; int back[2]; uint salt, steps; };
struct F { packed_uint3 a; uint b, c; };
struct G { ushort a; ushort b[4]; };
struct H { uint2 a[2]; float3 b; uint c[3]; };
struct S { uint4 a; uint b; ushort c, d; uint2 e; };
''')
def index(k, n):
    """An index into buffer n, in range; signed ones may lie in front of the address when the program bound it behind the start."""
    e = R.choice(['id', 'id * 3 + i', 'id + i', '(id ^ i) * 5', 'h', 'h >> 7', 'id * p.steps + i', 'i * 9 + p.salt', 'id + (i << 4)', 'uint(lid) + i * 64', 'id * p.steps * 3 + i', '(h & 1023) * 5 + (i << 2)', 'h >> i'])
    form = R.randrange(8)
    if form < 4: return f'(({e}) & p.mask[{n}])'
    if form == 4: return f'(ushort(({e}) & min(p.mask[{n}], 65535u)))'
    if form == 5: return f'(int(({e}) & p.mask[{n}]))'
    if form == 6: return f'(int(({e}) & p.mask[{n}]) - p.back[{n}])'
    return f'(long(({e}) & p.mask[{n}]) - long(p.back[{n}]))'
names = []
for k in range(count):
    a, b = R.choice(list(T)), R.choice(list(T))
    space = R.choice(['device const', 'constant', 'device const'])
    counter = R.random() < .2; barrier = R.random() < .1; local = R.random() < .15
    lines, helpers = [], ''
    def load(depth):
        n = R.randrange(2); t = (a, b)[n]; p = 'ab'[n]; form = R.randrange(7); i = index(k, n); pad = '  ' * depth
        conv = T[t][2].replace('v', 'x')
        if form < 3: return f'{pad}{{ auto x = {p}[{i}]; h = mixed(h, {conv}); }}\n'
        if form == 3: return f'{pad}{{ auto q = {p} + {i}; auto x = *q; h = mixed(h, {conv}); }}\n'
        if form == 4: return f'{pad}if (h & {R.choice([1, 2, 4])}) {{ auto x = {p}[{i}]; h = mixed(h, {conv}); }}\n'
        if form == 5: return f'{pad}{{ auto q = {p} + {i}; q = (h & 8) ? q : {p}; auto x = q[0]; h = mixed(h, {conv}); }}\n'
        return f'{pad}h = read{n}_{k}({p}, {i}, h);\n'
    for n, (t, s) in enumerate([(a, 'device const'), (b, space)]):
        helpers += f'static uint read{n}_{k}({s} {t} *q, long at, uint h) {{ auto x = q[at]; return mixed(h, {T[t][2].replace("v", "x")}); }}\n'
    body = ''.join(load(1) for _ in range(R.randrange(1, 4)))
    body += f'  for (; i < {R.choice(["4", "p.steps", "9", "16"])}; i++) {{\n' + ''.join(load(2) for _ in range(R.randrange(1, 5))) + '  }\n'
    if local: body += '  m[lid & 63] = h; threadgroup_barrier(mem_flags::mem_threadgroup); h = mixed(h, m[(lid + 1) & 63]);\n'
    if counter: body += '  atomic_fetch_add_explicit(&c[h & 15], 1, memory_order_relaxed);\n'
    if barrier: body += '  threadgroup_barrier(mem_flags::mem_device);\n' + load(1)
    print('static uint mixed(uint h, uint v) { return (h ^ v) * 2654435761u + (h >> 15); }' if k == 0 else '')
    print(helpers + f'kernel void r{k}(device const {a} *a [[buffer(0)]], {space} {b} *b [[buffer(1)]], device uint *out [[buffer(2)]], constant P &p [[buffer(3)]], device atomic_uint *c [[buffer(4)]], '
          f'{"threadgroup uint *m [[threadgroup(0)]], " if local else ""}uint id [[thread_position_in_grid]], ushort lid [[thread_index_in_threadgroup]]) {{\n  uint h = id * 40503u + p.salt, i = 0;\n{body}  out[id] = h;\n}}\n')
    names.append(f'r{k} {T[a][0]} {T[a][1]} {T[b][0]} {T[b][1]} {int(local)}')
(folder / 'list.txt').write_text('\n'.join(names) + '\n')
print('''// What gpubuffers.mm knows the answers of.
kernel void step(device const uint *a [[buffer(0)]], device uint *b [[buffer(1)]], constant uint2 &k [[buffer(2)]], uint id [[thread_position_in_grid]]) { b[id] = a[(id * 7 + k.x) & k.y] * 1664525u + a[id] + k.x; }
kernel void own(device const uint *a [[buffer(0)]], device uint *b [[buffer(1)]], constant uint2 &k [[buffer(2)]], uint id [[thread_position_in_grid]]) { uint x = a[id]; b[id] = x * 1664525u + k.x; }
kernel void twice(device const uint *a [[buffer(0)]], device uint *b [[buffer(1)]], constant uint2 &k [[buffer(2)]], uint id [[thread_position_in_grid]]) { uint x = a[id]; for (uint i = 0; i < 4; i++) { b[id] = x * 1664525u + k.x + i; x = a[id] + i; } b[id] = x; }
kernel void image(device const uint *a [[buffer(0)]], texture2d<uint, access::write> t [[texture(0)]], constant uint2 &k [[buffer(2)]], uint2 id [[thread_position_in_grid]]) { uint i = id.y * 256 + id.x; t.write(a[i] * 1664525u + k.x, id); }
kernel void before(device const uint *a [[buffer(0)]], device uint *b [[buffer(1)]], constant int2 &k [[buffer(2)]], uint id [[thread_position_in_grid]]) { int i = int(id & 255) - k.x; b[id] = a[i] ^ id; }
kernel void past(device const uint *a [[buffer(0)]], device uint *b [[buffer(1)]], constant uint2 &k [[buffer(2)]], uint id [[thread_position_in_grid]]) { b[id] = a[id + k.x]; }
kernel void table(constant uint *a [[buffer(0)]], device uint *b [[buffer(1)]], constant uint2 &k [[buffer(2)]], uint id [[thread_position_in_grid]]) { b[id] = a[(id * 5 + k.x) & 63] + id; }
struct Held { device uint *p; }; kernel void through(device const uint *a [[buffer(0)]], device uint *b [[buffer(1)]], constant uint2 &k [[buffer(2)]], device const Held &h [[buffer(3)]], uint id [[thread_position_in_grid]]) { uint x = a[id]; h.p[id] = x + k.x; threadgroup_barrier(mem_flags::mem_device); b[id] = a[id] + x; }
kernel void huge(device const uint *a [[buffer(0)]], device uint *b [[buffer(1)]], constant uint2 &k [[buffer(2)]], uint id [[thread_position_in_grid]]) { b[id] = a[(id & 1023) + (id & 1) * k.x]; }
''')

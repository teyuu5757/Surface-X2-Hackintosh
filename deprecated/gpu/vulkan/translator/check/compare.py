# SPDX-License-Identifier: GPL-2.0-or-later
"""compare-raw.py A B: the scenes of two runs of scenes.mm (SCENES_RAW) whose bytes differ, and by how much in the format's own channels."""
import struct, sys
def read(p):
    out, d, i = {}, open(p, 'rb').read(), 0
    while i < len(d):
        e = d.index(b'\n', i); name, n = d[i:e].decode().rsplit('|', 1); n = int(n)
        out[name.strip()] = d[e+1:e+1+n]; i = e + 1 + n
    return out
def channels(name, b):
    f = name.split()[0]
    if 'swizzled' in name or 'read as written' in name: f = 'rgba8'
    if f in ('bgr10a2', 'rgb10a2', 'bgr10xr', 'bgr10xrs'):
        return [w >> s & 1023 for w, in struct.iter_unpack('<I', b) for s in (0, 10, 20)]
    if f == 'bgra10xr': return [v >> 6 for v, in struct.iter_unpack('<H', b)]
    if f in ('rgba16f', 'r16f'): return [v for v, in struct.iter_unpack('<H', b)]
    return list(b)
a, b = read(sys.argv[1]), read(sys.argv[2]); same = most = 0
for n in a:
    if a[n] == b.get(n): same += 1; continue
    if n not in b: sys.exit(n + ' is missing')
    x, y = channels(n, a[n]), channels(n, b[n]); d = [abs(p - q) for p, q in zip(x, y)]; most = max(most, max(d))
    if 'xr' not in n: sys.exit(n + ' differs')
    print(f'{n:44} {sum(v > 0 for v in d):6} of {len(d)} channels differ, by at most {max(d)}')
# The extended-range formats are rounded otherwise by the rewritten library: by one step of 1023, by two in one sRGB case.
if len(a) != len(b) or same < 186 or most > 2: sys.exit(f'{same} of {len(a)} the same, others by up to {most}')
print(f'PASS {same} of {len(a)} pictures equal to the older library\'s, the others (extended range) within {most} steps of 1023')

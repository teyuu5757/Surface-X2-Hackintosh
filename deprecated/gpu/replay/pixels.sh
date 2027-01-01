#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# The same pictures with the system's Metal, r30c's plug-in and this one, compared pixel by pixel.
source scripts/release/env.sh
H=$D
N=third_party/snapdragon-hackintosh/stage4-native-metal/probes
python3 -B - "$N" "$H" <<'PY'
from pathlib import Path
import sys
n,h=map(Path,sys.argv[1:])
s=(n/'pixel_regression.m').read_text()
s=s.replace('int main(int argc,', '''@protocol LocalSurfaceFactory
- (id)initWithAcceleratorPort:(unsigned)service;
@end
static id<MTLDevice> localDevice(void) {
    if (!getenv("LOCAL_SURFACE_BUNDLE")) return MTLCreateSystemDefaultDevice();
    NSBundle *pack=[NSBundle bundleWithPath:[NSString stringWithUTF8String:getenv("LOCAL_SURFACE_BUNDLE")]];
    if (![pack load]) return nil;
    return (id<MTLDevice>)[(id<LocalSurfaceFactory>)[[pack principalClass] alloc] initWithAcceleratorPort:0];
}
int main(int argc,''').replace('dev = MTLCreateSystemDefaultDevice();','dev = localDevice();')
(h/'regression.m').write_text(s)
PY
clang -fobjc-arc -fblocks -O2 "$H/regression.m" -framework AppKit -framework CoreImage -framework Foundation -framework IOSurface -framework Metal -framework QuartzCore -o "$H/pixel" >"$H/pixel-build.log" 2>&1 || { tail -10 "$H/pixel-build.log"; exit 1; }
for f in before after; do
  "$H/pixel" "$H/pixel-$f" > "$H/pixel-$f.log" 2>&1
done
python3 -B "$N/compare_pixels.py" "$H/pixel-before" "$H/pixel-after" > "$H/compare.log"
tail -2 "$H/compare.log"
for run in r30c new; do
  plug="$PWD/build/surface-m7/desktop-r30c/plugin/SurfaceMetalR30.bundle"
  if [[ "$run" = new ]]; then plug="$PWD/$H/plugin/$METAL.bundle"; fi
  LOCAL_SURFACE_BUNDLE="$plug" "$H/pixel" "$H/device-$run" > "$H/device-$run.log" 2>&1 || { tail -4 "$H/device-$run.log" |cut -c1-130; exit 2; }
  head -2 "$H/device-$run.log" |cut -c1-110
done
python3 -B "$N/compare_pixels.py" "$H/device-r30c" "$H/device-new" > "$H/device-compare.log"
tail -2 "$H/device-compare.log"

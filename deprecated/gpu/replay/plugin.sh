#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# The Metal plug-in of the first route: build it, and run it against a stand-in for the kernel.
source scripts/release/env.sh
here="$PWD/$D"
src=drivers/gpu
repo=refs/AFK-surf_xnulinux
cpu=build/surface-m5/upstream-xnulinux/v2026.12.7/XnuCpuMetal.bundle
testdevice() {
  /usr/bin/clang++ -std=c++20 -fobjc-arc -arch "$1" -mmacosx-version-min=27.0 "$2" -framework Foundation -framework Metal -framework IOSurface -o "$3"
}
mkdir -p "$here/plugin"
python3 -B scripts/release/mock_plugin.py "$here"
for out in plugin host-stub; do
  dir="$here/$out"
  if [[ ! -d "$dir/XnuCpuMetal.bundle" ]]; then cp -cR "$PWD/$cpu" "$dir/"; fi
  pack=$dir/$METAL.bundle
  if [[ -d "$pack" ]]; then mv "$pack" "$(mktemp -d "$here/prev.XXXXXX")"; fi
  tool="$src/metal-plugin/build.py"
  [[ "$out" = plugin ]] || tool=$dir/build.py
  python3 -B "$tool" "$repo" "$cpu" "$pack" > "$here/$out.log" 2>&1 || { grep -C1 -iE 'error:|ValueError' "$here/$out.log" | head -20; exit 1; }
  tail -1 "$here/$out.log"
  if [[ "$out" = plugin ]]; then
    for arch in arm64 arm64e; do
      testdevice "$arch" "tests/gpu/plugin.mm" "$here/test-$arch"
      "$here/test-$arch" "$pack" >> "$here/load.log" 2>&1 || { tail -6 "$here/load.log"; exit 1; }
    done
    grep PASS "$here/load.log"|tail -4
  else
    testdevice arm64 "$dir/host.mm" "$dir/test"
    "$dir/test" "$pack" > "$dir/hardware.log" 2>&1 || { tail -6 "$dir/hardware.log"; exit 1; }
    S29_TEST_BUSY=1 "$dir/test" "$pack" > "$dir/busy.log" 2>&1 || { tail -6 "$dir/busy.log"; exit 1; }
    grep -hE 'HOST TEST ONLY (mixed|draw|check)|^PASS' "$dir"/{hardware,busy}.log|tail -20
  fi
done
dir=$here/host-stub
pack=$dir/$METAL.bundle
S29_DELAY=1 "$dir/test" "$pack" > "$dir/delay.log" 2>&1
S29_BAD=1 "$dir/test" "$pack" > "$dir/bad.log" 2>&1
grep -E 'HOST TEST ONLY ack=1 timeout=0 mismatch=0 wait=[1-9][0-9]{3}' "$dir/delay.log"
grep -F 'HOST TEST ONLY ack=0 timeout=0 mismatch=1 ' "$dir/bad.log"

#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The pictures of the translation layer that build.sh made, against those of the one in xnulinux's CPU plug-in: some two hundred
# scenes (15 formats, private and over surfaces, video, multisampling, depth, kernels, argument buffers, events) on the CPU
# renderer, by both halves of the library, byte for byte. What it does on the Adreno driver is checked by ../native/route.sh.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; REPO="$(cd "$HERE/../../.." && pwd)"
OLD="$REPO/build/surface-m5/upstream-xnulinux/v2026.12.7/XnuCpuMetal.bundle"
NEW="$REPO/build/surface-m7/translator/out/libxnu_m2v.dylib"
W="$REPO/build/surface-m7/translator/check"; rm -rf "$W"; mkdir -p "$W"
xcrun metal "$HERE/check/scenes.metal" -o "$W/scenes.metallib"
cp -cR "$OLD" "$W/XnuCpuMetal.bundle"
cp "$NEW" "$W/XnuCpuMetal.bundle/Contents/Frameworks/libxnu_m2v.dylib"
codesign -f -s - "$W/XnuCpuMetal.bundle" 2>/dev/null
run() { SCENES_RAW="$W/$1.raw" XNU_CPU_METAL_CACHE_DIR="$W/cache-$1" "$W/scenes-$3" "$2" XnuCpuMetalDevice "$W/scenes.metallib" > "$W/$1.txt" 2> "$W/$1.err" || { tail -3 "$W/$1.err"; exit 1; }; }
jobs=()
for arch in arm64 arm64e; do
  clang++ -arch $arch -std=c++20 -O2 -fobjc-arc -Wno-multichar -Wno-four-char-constants "$HERE/check/scenes.mm" -framework Foundation -framework Metal -framework IOSurface -framework CoreVideo -framework QuartzCore -o "$W/scenes-$arch"
  run old-$arch "$OLD" $arch & jobs+=($!)
  run new-$arch "$W/XnuCpuMetal.bundle" $arch & jobs+=($!)
done
for job in "${jobs[@]}"; do wait $job; done
for arch in arm64 arm64e; do python3 -B "$HERE/check/compare.py" "$W/old-$arch.raw" "$W/new-$arch.raw" | tail -1; done

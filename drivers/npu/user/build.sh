#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# build.sh OUT: what programs need to use the NPU, for the Surface. All but npu-check.c is Guoguang's (Snapdragon Hackintosh, cdsp-npu, BSD-2-Clause-Patent):
#   libx1e_npu_skel.so    the module that runs on the NPU, by clang for Hexagon in the Linux container of this worktree (build/container), with what
#                         the X2's generation wants otherwise: ordinary floats in memory (floats.h) and another way to the matrix unit (patches/0001)
#   libcdsprpc.dylib      his library
#   x1e-npu-bench         his test of right results and speed
#   npu-check             ours, step by step
#   x1e-npud              his service that has the one program on the NPU and calculates for all others
#   x1e-aned              his service in place of Apple's for the neural engine: it translates models, and takes the processor where the NPU cannot
#   x1e-ane-stat          what both have done so far
# The two services have changes, too (patches/0002): pictures of other programs come from the kernel directly, and the NPU may come later.
# The module is made for the generation V73, which the X2's V81 runs as well: Microsoft's package for this machine has programs for V73 and V79.
set -euo pipefail
cd "$(dirname "$0")/../../.."
up=third_party/snapdragon-hackintosh out=${1:?usage: build.sh OUT}
mkdir -p "$out"
image=$(docker inspect -f '{{.Image}}' "${CONTAINER:-$(<build/container)}")          # one with clang 21 for Hexagon; only its image is used
work=$(mktemp -d)
trap 'rm -r "$work"' EXIT
# A copy with our changes, laid out as upstream's tree.
cp -R $up/cdsp-npu "$work/cdsp-npu"
ln -s "$PWD/$up/stage1-kc" "$work/stage1-kc"
from="$work/cdsp-npu"
for p in drivers/npu/user/patches/*.patch; do patch -s -F 0 -d "$from" -p1 < "$p"; done
cp drivers/npu/user/floats.h "$from/"
# In a container of its own that leaves nothing behind. Without the system's headers, for those of Linux are not the NPU's.
(cd "$from" && COPYFILE_DISABLE=1 tar --no-xattrs -cf - npu_skel.c ./*.h hexagon_skel.lds) | docker run --rm -i --tmpfs /w --entrypoint bash "$image" -c '
  set -e; cd /w; tar --no-same-owner -xf -
  /usr/lib/llvm-21/bin/clang --target=hexagon -mv73 -mhvx -mhvx-length=128b -O2 -include floats.h -ffreestanding -nostdlibinc -fPIC -shared -nostdlib \
    -fuse-ld=lld --ld-path=/usr/lib/llvm-21/bin/ld.lld -Wl,--hash-style=sysv -T hexagon_skel.lds -o skel.so npu_skel.c >&2
  /usr/lib/llvm-21/bin/llvm-objdump -d --mattr=+hvxv73,+hvx-length128b --no-show-raw-insn skel.so > skel.txt
  tar -cf - skel.so skel.txt' | tar -xf - -C "$work"
python3 -I drivers/npu/user/floats.py < "$work/skel.txt"
cp "$work/skel.so" "$out/libx1e_npu_skel.so"
mac=(-arch arm64 -mmacosx-version-min=27.0 -O2 -ffile-prefix-map="$work"=. -ffile-prefix-map="$PWD"=. -framework CoreFoundation -framework IOKit)
rpc=drivers/npu/Wishes.c
xcrun clang "${mac[@]}" -Wall -Wno-gnu-folding-constant -dynamiclib "$from/libcdsprpc.c" $rpc -install_name /usr/local/lib/libcdsprpc.dylib -o "$out/libcdsprpc.dylib"
xcrun clang "${mac[@]}" -Wall -Wno-gnu-folding-constant "$from/x1e_npu_bench.c" "$out/libcdsprpc.dylib" -o "$out/x1e-npu-bench" &
xcrun clang "${mac[@]}" -Wall -Wno-gnu-folding-constant drivers/npu/user/npu-check.c $rpc -o "$out/npu-check" &
xcrun clang "${mac[@]}" -w "$from/npud/x1e_npud.c" "$out/libcdsprpc.dylib" -o "$out/x1e-npud" &
xcrun clang "${mac[@]}" -w "$from/ane_bridge/x1e_ane_stat.c" -o "$out/x1e-ane-stat" &
xcrun clang++ "${mac[@]}" -w -std=c++17 -DACCELERATE_NEW_LAPACK -fobjc-arc "$from/ane_system/x1e_aned.mm" -framework Foundation -framework IOSurface -framework Accelerate -o "$out/x1e-aned" &
for job in $(jobs -p); do wait "$job"; done
for f in libcdsprpc.dylib x1e-npu-bench npu-check x1e-npud x1e-ane-stat x1e-aned; do
  rights=()
  [[ $f == x1e-aned ]] && rights=(--entitlements "$from/ane_system/x1e-aned.entitlements")
  strip -S -x "$out/$f"
  codesign --force --sign - "${rights[@]+"${rights[@]}"}" --identifier "org.surfacedarwin.npu.$f" "$out/$f"
  codesign --verify --strict "$out/$f"
done

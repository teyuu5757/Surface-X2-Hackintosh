#!/bin/bash
# SPDX-License-Identifier: MIT
# build.sh OUT: what programs need to use the NPU, for the Surface. All but npu-check.c is Guoguang's (Snapdragon Hackintosh, cdsp-npu, BSD-2-Clause-Patent):
#   libx1e_npu_skel.so    the module that runs on the NPU, by clang for Hexagon in the Linux container of this worktree (build/container), with what
#                         the X2's generation wants otherwise: ordinary floats in memory (floats.h) and another way to the matrix unit (patches/0001)
#   libcdsprpc.dylib      his library
#   x1e-npu-bench         his test of right results and speed
#   npu-check             ours, step by step
# The module is made for the generation V73, which the X2's V81 runs as well: Microsoft's package for this machine has programs for V73 and V79.
set -euo pipefail
cd "$(dirname "$0")/../../.."
from=third_party/snapdragon-hackintosh/cdsp-npu out=${1:?usage: build.sh OUT}
mkdir -p "$out"
image=$(docker inspect -f '{{.Image}}' "${CONTAINER:-$(<build/container)}")          # one with clang 21 for Hexagon; only its image is used
# In a container of its own that leaves nothing behind. Without the system's headers, for those of Linux are not the NPU's.
work=$(mktemp -d)
trap 'rm -r "$work"' EXIT
cp $from/npu_skel.c $from/*.h $from/hexagon_skel.lds drivers/npu/user/floats.h "$work/"
patch -s -d "$work" -p1 < drivers/npu/user/patches/0001-npu-skel-the-matrix-unit-of-v81.patch
COPYFILE_DISABLE=1 tar --no-xattrs -cf - -C "$work" . | docker run --rm -i --tmpfs /w --entrypoint bash "$image" -c '
  set -e; cd /w; tar --no-same-owner -xf -
  /usr/lib/llvm-21/bin/clang --target=hexagon -mv73 -mhvx -mhvx-length=128b -O2 -include floats.h -ffreestanding -nostdlibinc -fPIC -shared -nostdlib \
    -fuse-ld=lld --ld-path=/usr/lib/llvm-21/bin/ld.lld -Wl,--hash-style=sysv -T hexagon_skel.lds -o skel.so npu_skel.c >&2
  /usr/lib/llvm-21/bin/llvm-objdump -d --mattr=+hvxv73,+hvx-length128b --no-show-raw-insn skel.so > skel.txt
  tar -cf - skel.so skel.txt' | tar -xf - -C "$work"
python3 -I drivers/npu/user/floats.py < "$work/skel.txt"
cp "$work/skel.so" "$out/libx1e_npu_skel.so"
mac=(xcrun clang -arch arm64 -mmacosx-version-min=27.0 -O2 -Wall -Wno-gnu-folding-constant -ffile-prefix-map="$PWD"=. -framework CoreFoundation -framework IOKit)
rpc=drivers/npu/Wishes.c
"${mac[@]}" -dynamiclib $from/libcdsprpc.c $rpc -install_name /usr/local/lib/libcdsprpc.dylib -o "$out/libcdsprpc.dylib"
"${mac[@]}" $from/x1e_npu_bench.c "$out/libcdsprpc.dylib" -o "$out/x1e-npu-bench"
"${mac[@]}" drivers/npu/user/npu-check.c $rpc -o "$out/npu-check"
for f in libcdsprpc.dylib x1e-npu-bench npu-check; do
  strip -S -x "$out/$f"
  codesign --force --sign - --identifier "org.surfacedarwin.npu.$f" "$out/$f"
  codesign --verify --strict "$out/$f"
done

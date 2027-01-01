#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# build.sh OUT: the helper program of the video unit for the Surface, OUT/x1e-vt-encoderd. It is Guoguang's (Snapdragon Hackintosh,
# stage1-kc/native-video/daemon, BSD-2-Clause-Patent) with patches/: what VideoToolbox asks the "video unit outside of the virtual machine" for, it has the
# driver do (SurfaceVideo.cpp). Both kinds of code, as upstream builds it.
set -euo pipefail
cd "$(dirname "$0")/../../.."
from=third_party/snapdragon-hackintosh/stage1-kc/native-video out=${1:?usage: build.sh OUT}
mkdir -p "$out"
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
cp -R $from/daemon $from/X1EVideoParavirtAbi.h "$work/"
for p in drivers/video/helper/patches/*.patch; do patch -s -d "$work/daemon" -p1 < "$p"; done
jobs=()
for arch in arm64 arm64e; do
  # Nothing of where it was built stays in it.
  xcrun clang++ -arch $arch -mmacosx-version-min=27.0 -std=c++20 -fobjc-arc -O2 -Wall -Wextra -Wno-deprecated-declarations -I"$work" -I"$work/daemon" \
    -ffile-prefix-map="$work"=. -framework Foundation -framework IOKit -framework CoreMedia -framework CoreVideo -framework VideoToolbox \
    "$work/daemon/x1e_vt_encoderd.mm" -o "$work/$arch" &
  jobs+=($!)
done
for j in "${jobs[@]}"; do wait "$j"; done     # a compiler that failed ends it here
lipo -create "$work/arm64" "$work/arm64e" -output "$out/x1e-vt-encoderd"
strip -S -x "$out/x1e-vt-encoderd"
codesign --force --sign - --identifier org.surfacedarwin.video "$out/x1e-vt-encoderd"
codesign --verify --strict "$out/x1e-vt-encoderd"

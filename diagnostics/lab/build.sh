#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# The development tool for the Surface: build.sh OUT makes the program, build.sh OUT TRIAL.cpp a trial for `lab serve`.
set -e
cd "$(dirname "$0")"
U=../../third_party/snapdragon-hackintosh/stage1-kc
F="-arch arm64 -mmacosx-version-min=26.0 -O2 -Wall"
T=${TMPDIR:-/tmp}/surface-lab-objects
mkdir -p "$T"
for f in $U/native-display/QcomSmem.c $U/native-display/QcomSmp2p.c $U/native-display/QcomGlink.c $U/native-display/QcomMdt.c \
         $U/native-display/QcomRpmh.c $U/native-display/QcomQrtr.c $U/native-display/X1EFastRpcCore.c $U/native-audio/X1EGpr.c ../../drivers/touch/i2c-hid/geni-i2c.c ../../drivers/audio/SurfaceReach.c ../../drivers/audio/Codec.cpp ../../drivers/camera/SurfaceISP.c; do
    o="$T/$(basename "$f").o"
    [ "$o" -nt "$f" ] || case $f in *.cpp) clang++ $F -std=c++20 -c "$f" -o "$o" ;; *) clang $F -c "$f" -o "$o" ;; esac
done
if [ -n "$2" ]; then
    clang++ $F -std=c++20 -Wextra -Werror -dynamiclib "$2" "$T"/*.o -framework IOKit -framework CoreFoundation -framework CoreGraphics -framework ImageIO -o "$1"
else
    clang++ $F -std=c++20 -Wextra -Werror lab.cpp "$T"/*.o -framework IOKit -framework CoreFoundation -framework CoreGraphics -framework ImageIO -o "$1"
fi
codesign -f -s - "$1" 2>/dev/null

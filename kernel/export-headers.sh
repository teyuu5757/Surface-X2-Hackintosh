#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Materialize the local SDK's USB interfaces in build/ for the Linux compile.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
sdk="$(xcrun --sdk macosx --show-sdk-path)"
out="$root/build/surface-m5/headers"
if [ -e "$out" ] || [ -L "$out" ]; then
    echo "Preserve or move existing headers first." >&2
    exit 1
fi
umask 077
mkdir -p "$(dirname "$out")"
tmp="$(mktemp -d "$out.tmp.XXXXXXXX")"
(
    cd "$sdk/System/Library/Frameworks/Kernel.framework/Headers"
    for sub in IOKit HIDDriverKit USBDriverKit; do
        if [ -d "$sub" ]; then cp -RL "$sub" "$tmp/"; fi
    done
)
for file in TargetConditionals.h Availability.h AvailabilityInternal.h AvailabilityVersions.h \
            AvailabilityMacros.h AvailabilityInternalLegacy.h AssertMacros.h; do
    if [ -f "$sdk/usr/include/$file" ]; then cp -L "$sdk/usr/include/$file" "$tmp/"; fi
done
test -f "$tmp/IOKit/usb/IOUSBHostInterface.h"
test -f "$tmp/IOKit/usb/IOUSBHostPipe.h"
test -f "$tmp/USBDriverKit/IOUSBHostDevice.h"
mv "$tmp" "$out"
echo "Staged local SDK headers under build/surface-m5/headers"

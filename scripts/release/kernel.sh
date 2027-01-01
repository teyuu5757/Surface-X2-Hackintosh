#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# The kernel collection, the loader and the folder for the external disk's ESP (esp). own.sh makes the one for the internal disk of it.
source scripts/release/env.sh
container
linux mkdir -p "$D/firmware"
for f in "$D"/firmware/*; do docker cp -q "$f" "$C:/project/$f"; done
sources
# The GPU's core (drivers/gpu/turnip) is built from TurnipMetal's two trees on this Mac: they go to the container with a stamp of
# what they are.
python3 -B drivers/gpu/turnip/build.py sources
linux python3 -B kernel/collection.py --storage build/surface-m5/v35probe.json --urs1 --sam > "$D/collection.log" 2>&1 || { tail -25 "$D/collection.log" | cut -c1-200; exit 1; }
for i in m5.kc record.json; do docker cp -q "$C:/project/$V/$i" "$V/$i"; done
desktop > "$D/desktop.log" 2>&1 || { tail -15 "$D/desktop.log"; exit 1; }
docker cp -q "$V/SurfaceM5.h" "$C:/project/$V/SurfaceM5.h"
linux bash boot/build-unixnu-efi.sh --surface-m6-sam > "$D/efi.log" 2>&1 || { tail -24 "$D/efi.log" | cut -c1-165; exit 1; }
docker cp -q "$C:/project/$V/efi/." "$V/efi"
desktop --verify
if [[ -d "$V/esp" ]]; then mv "$V/esp" "$(mktemp -d "$D/check.XXXXXX")/esp"; fi
desktop --stage "$V/esp"
# What goes to the disk is always what was built last.
if [[ -e "$D/esp" ]]; then mv "$D/esp" "$(mktemp -d "$D/check.XXXXXX")/esp"; fi
cp -cR "$V/esp" "$D/esp"
# Kernel threads have 16 KB of stack, and no test on this Mac sees one that is used up: a function over its driver's limit does not go to the disk.
python3 -B diagnostics/stack_check.py "$D/esp/EFI/UniXNU/m5.kc" > "$D/stack.json" || { sed -n '/"over"/,$p' "$D/stack.json"; exit 1; }

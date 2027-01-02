#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# 27.3-0.1.6. The same kernel with the drivers for the emulator, and the start files for its two disks: the external one, and the internal
# one with the identities in $2 (ids.json of installer/internal_image.py). tests/system/run_internal.py uses them.
# With "back" as $3 the internal disk's are made twice: esp-own has pages of 16 KB as always, and esp-own-4 has 4 KB (run_internal.py off WORK back).
# The whole start line is compiled into the loader, and it starts nothing with another one.
source scripts/release/env.sh
IDS=${2:?ids.json of the copy}
W=build/surface-m5/26C60/virt-apfs
container
sources tests/storage tests/cpu
# COLLECTION: another program that builds it, with one driver more (tests/cpu/call_trial.py).
linux python3 -B ${COLLECTION:-kernel/collection.py} --virt-apfs > "$D/virt-collection.log" 2>&1 || { tail -25 "$D/virt-collection.log" | cut -c1-200; exit 1; }
for i in m5.kc record.json; do docker cp -q "$C:/project/$W/$i" "$W/$i"; done
virt() { python3 -B installer/desktop.py build/surface-m5/macvm-workspace/mac.img --virt --own "$IDS" "$@"; }
start_files() {
  virt
  docker cp -q "$W/SurfaceM5.h" "$C:/project/$W/SurfaceM5.h"
  linux bash boot/build-unixnu-efi.sh --surface-m5-virt-apfs > "$D/virt-efi.log" 2>&1 || { tail -24 "$D/virt-efi.log" | cut -c1-165; exit 1; }
  docker cp -q "$C:/project/$W/efi/." "$W/efi"
  for i in esp esp-own; do if [[ -d "$W/$i" ]]; then mv "$W/$i" "$(mktemp -d "$D/check.XXXXXX")/$i"; fi; done
  virt --stage "$W/esp" --stage-own "$W/esp-own"
}
if [[ ${3:-} == back ]]; then
  SURFACE_PAGES=4 start_files
  if [[ -d "$W/esp-own-4" ]]; then mv "$W/esp-own-4" "$(mktemp -d "$D/check.XXXXXX")/esp-own-4"; fi
  mv "$W/esp-own" "$W/esp-own-4"
  export SURFACE_PAGES=16
fi
start_files

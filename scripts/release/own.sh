#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# 27.3-0.1.6. After kernel.sh and installer/internal_image.py: the start files for the internal disk, with the identities in $2 (ids.json).
# The kernel is the same; the loader and the tree know the volumes there. Leaves $D/own/esp and, as it goes to the disk, $D/own/boot.img.
source scripts/release/env.sh
IDS=${2:?ids.json of the copy for the internal disk}
# --camera-once as $3: the menu of the internal disk also has the start that registers the camera extension (installer/desktop.py).
ONCE=(${3:+"$3"})
O="$D/own"
mkdir -p "$O"
container
sources
[[ "$(docker exec "$C" sha256sum "/project/$V/m5.kc" | cut -d' ' -f1)" = "$(shasum -a 256 "$D/esp/EFI/UniXNU/m5.kc" | cut -d' ' -f1)" ]] || { echo "run kernel.sh first" >&2; exit 1; }
desktop --own "$IDS" ${ONCE[@]+"${ONCE[@]}"} > "$O/desktop.log" 2>&1 || { tail -15 "$O/desktop.log"; exit 1; }
docker cp -q "$V/SurfaceM5.h" "$C:/project/$V/SurfaceM5.h"
linux bash boot/build-unixnu-efi.sh --surface-m6-sam > "$O/efi.log" 2>&1 || { tail -24 "$O/efi.log" | cut -c1-165; exit 1; }
docker cp -q "$C:/project/$V/efi/." "$V/efi"
for i in esp boot.img; do if [[ -e "$O/$i" ]]; then mv "$O/$i" "$(mktemp -d "$D/check.XXXXXX")/$i"; fi; done
for i in esp esp-own; do if [[ -d "$V/$i" ]]; then mv "$V/$i" "$(mktemp -d "$D/check.XXXXXX")/$i"; fi; done
desktop --own "$IDS" ${ONCE[@]+"${ONCE[@]}"} --stage "$V/esp" --stage-own "$V/esp-own"
cp -cR "$V/esp-own" "$O/esp"
python3 -B - "$O" <<'PY'
import sys
from pathlib import Path
sys.path.insert(0, "installer")
import disk_layout, internal_image, last_words
folder = Path(sys.argv[1])
(folder / last_words.NAME).write_bytes(last_words.content())
mib, = (size for name, _, size in disk_layout.OWN if name == "boot")
internal_image.fat(folder / "boot.img", mib, "SURFACEX2", [(folder / last_words.NAME, last_words.NAME), (folder / "esp/EFI", "EFI"), (folder / "esp/License-corecrypto.txt", "License-corecrypto.txt")])
print("PASS", folder / "boot.img")
PY

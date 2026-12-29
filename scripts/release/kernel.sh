#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The kernel collection, the loader and the folder for the ESP.
source scripts/release/env.sh
container
linux mkdir -p "$D/firmware"
for f in "$D"/firmware/*; do docker cp -q "$f" "$C:/project/$f"; done
# The container gets the sources as they are now, and keeps no file that is gone.
git ls-files -z -co --exclude-standard "${SOURCES[@]}" | COPYFILE_DISABLE=1 tar --no-xattrs --null -T - -cf - |
  docker exec -i "$C" bash -c 'cd /project && rm -rf "$@" && tar --no-same-owner -xf -' -- "${SOURCES[@]}"
# The GPU's other route (drivers/gpu/turnip) is built in when TurnipMetal's two trees are on this Mac: they go to the container
# with a stamp of what they are. Without them the container keeps none, and the collection is built without that route.
if [[ -d build/surface-m7/turnipmetal/work/tm && -d build/surface-m7/turnipmetal/src/onepluspad-2pro-macos ]]; then
  python3 -B drivers/gpu/turnip/build.py sources
else
  docker exec "$C" rm -rf /project/build/surface-m7/turnipmetal
  rm -f build/surface-m7/turnipmetal/stamp.json
fi
linux python3 -B kernel/collection.py --storage build/surface-m5/v35probe.json --urs1 --sam > "$D/collection.log" 2>&1 || { tail -25 "$D/collection.log" | cut -c1-200; exit 1; }
for i in m5.kc record.json; do docker cp -q "$C:/project/$V/$i" "$V/$i"; done
desktop > "$D/desktop.log" 2>&1 || { tail -15 "$D/desktop.log"; exit 1; }
docker cp -q "$V/SurfaceM5.h" "$C:/project/$V/SurfaceM5.h"
linux bash boot/build-unixnu-efi.sh --surface-m6-sam > "$D/efi.log" 2>&1 || { tail -24 "$D/efi.log" | cut -c1-165; exit 1; }
docker cp -q "$C:/project/$V/efi/." "$V/efi"
desktop --verify
if [[ -d "$V/esp" ]]; then mv "$V/esp" "$(mktemp -d "$D/check.XXXXXX")/esp"; fi
desktop --stage "$V/esp"
[[ ! -e "$D/esp" ]] && cp -cR "$V/esp" "$D/esp"

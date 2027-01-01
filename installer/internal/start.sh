#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# 27.3-0.1.8. Runs on the Surface, in the macOS of its internal disk: writes a new version to our own start partition and reads it back.
#
#   start.sh            says whether it could
#   start.sh --write    does it (as root); the old start partition is kept in before.img.gz
#
# Next to it are boot.img.gz, update.txt and driver.sums (installer/start_update.py). A new kernel asks for the Metal driver by the name of a
# folder on the system volume, which this script does not bring: without it there is no desktop (27.3-0.1.7). So that is looked at first.
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd "$(dirname "$0")" || exit 1
HERE=$PWD
stop() { echo "STOP: $*"; exit 1; }
value() { sed -n "s/^$1 //p" update.txt; }
VERSION=$(value version) WANT=$(value image) DRIVER=$(value driver) TYPE=$(value type) SIZE=$(value size)
[ -n "$VERSION" ] && [ ${#WANT} = 64 ] && [ -n "$DRIVER" ] && [ ${#TYPE} = 36 ] && [ -n "$SIZE" ] && [ -s driver.sums ] || stop "update.txt or driver.sums is not whole"

whole() {   # the folder $1 has the files of driver.sums, no others, and a good signature
    [ "$(cd "$1" 2>/dev/null && find . -type f | sed 's|^\./||' | sort)" = "$(sed 's/^[0-9a-f]*  //' driver.sums | sort)" ] &&
        (cd "$1" && shasum -a 256 -c "$HERE/driver.sums" >/dev/null 2>&1) && codesign --verify --strict "$1" 2>/dev/null
}
# The second is for the compiler service, whose sandbox maps code from /System/Library alone. Since 27.3-1.0.8 it has the driver's own name there as
# well: a version that goes back to the one before finds the compiler that belongs to that one (until then it was TurnipMetal.bundle for all).
for folder in "/Library/GPUBundles/$DRIVER.bundle" "/System/Library/Caches/$DRIVER.bundle"; do
    [ -d "$folder" ] || stop "$VERSION needs the graphics driver $folder, which is not here; nothing was written"
    whole "$folder" || stop "the graphics driver $folder is not the one that $VERSION needs; nothing was written"
done
echo "the graphics driver that $VERSION asks for is here and whole: $DRIVER"

D= N=0
for d in /dev/disk[0-9]*s[0-9]*; do
    p=${d#/dev/}
    case ${p#disk*s} in *s*) continue ;; esac
    info=$(diskutil info -plist "$p" 2>/dev/null) || continue
    [ "$(echo "$info" | plutil -extract Content raw - 2>/dev/null)" = "$TYPE" ] || continue
    [ "$(echo "$info" | plutil -extract TotalSize raw - 2>/dev/null)" = "$SIZE" ] || continue
    D=$p N=$((N + 1))
done
[ $N = 1 ] || stop "$N partitions of our type; nothing was written"
echo "the start partition is $D"
sum() { shasum -a 256 | cut -d' ' -f1; }
[ "$(gunzip -c boot.img.gz | sum)" = "$WANT" ] || stop "the file did not arrive whole; nothing was written"
echo "the new start partition is whole"
[ "$1" = --write ] || exit 0

diskutil unmount "$D" >/dev/null 2>&1
now=$(dd if="/dev/r$D" bs=1m 2>/dev/null | tee before.img | sum)
[ "$(sum < before.img)" = "$now" ] && [ "$(stat -f %z before.img)" = "$SIZE" ] && gzip -1 -f before.img || stop "the old one could not be kept; nothing was written"
gunzip -c boot.img.gz | dd of="/dev/r$D" bs=1m 2>/dev/null
sync
if [ "$(dd if="/dev/r$D" bs=1m 2>/dev/null | sum)" = "$WANT" ]; then
    echo "PASS: $VERSION was written and read back"
else
    echo "what was read back differs: the old one goes back"
    gunzip -c before.img.gz | dd of="/dev/r$D" bs=1m 2>/dev/null
    [ "$(dd if="/dev/r$D" bs=1m 2>/dev/null | sum)" = "$now" ] || stop "do not switch off: neither the new nor the old one is whole"
    stop "the old start partition is back"
fi

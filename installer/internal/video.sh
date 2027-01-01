#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# 27.3-0.3.1. Runs on the Surface, in the macOS of its internal disk: what the video unit needs beside the kernel.
#
#   video.sh              says what is there
#   video.sh --install    brings it (as root)
#   video.sh --remove     takes it away again (as root); films are then decoded by the CPU
#
# Next to it are video.sums and the three files that it names. They go to these places only:
#   /private/var/db/surface-2076/qcvss8480.mbn                the unit's firmware, from Qualcomm's graphics driver for Windows
#   /usr/local/libexec/x1e-vt-encoderd                        the helper between VideoToolbox and the driver
#   /Library/LaunchDaemons/org.surfacedarwin.video.plist      which starts it with the system
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd "$(dirname "$0")" || exit 1
stop() { echo "STOP: $*"; exit 1; }
DATA=/private/var/db/surface-2076 HELPER=/usr/local/libexec/x1e-vt-encoderd JOB=/Library/LaunchDaemons/org.surfacedarwin.video.plist
NAMES="org.surfacedarwin.video.plist qcvss8480.mbn x1e-vt-encoderd"
look() { for f in "$DATA/qcvss8480.mbn" "$HELPER" "$JOB"; do [ -e "$f" ] && echo "  there: $f" || echo "  not there: $f"; done; }

if [ "$1" = --remove ]; then
    [ "$(id -u)" = 0 ] || stop "as root"
    launchctl bootout system "$JOB" 2>/dev/null
    rm -f "$JOB" "$HELPER" "$DATA/qcvss8480.mbn"
    look
    echo "PASS: removed"
    exit 0
fi
[ "$(sed 's/^[0-9a-f]*  //' video.sums | sort | tr '\n' ' ')" = "$NAMES " ] || stop "video.sums names other files"
shasum -a 256 -c video.sums >/dev/null 2>&1 || stop "the files did not arrive whole"
codesign --verify --strict x1e-vt-encoderd && plutil -lint org.surfacedarwin.video.plist >/dev/null || stop "the helper or its job is not good"
echo "the files are whole"
look
[ "$1" = --install ] || exit 0
[ "$(id -u)" = 0 ] || stop "as root"

# Each beside its place first, then in one step. The driver reads the firmware only if nobody but root can write it.
bring() {   # from, to, mode
    if [ -e "$2" ] && cmp -s "$1" "$2"; then echo "  the same already: $2"; return; fi
    mkdir -p "$(dirname "$2")" && cp "$1" "$2.new" && chown root:wheel "$2.new" && chmod "$3" "$2.new" && mv -f "$2.new" "$2" || { rm -f "$2.new"; stop "$2 could not be brought; the old one is as it was"; }
}
[ -d "$DATA" ] || { mkdir -p "$DATA" && chown root:wheel "$DATA" && chmod 755 "$DATA"; } || stop "$DATA could not be made"
bring qcvss8480.mbn "$DATA/qcvss8480.mbn" 644
bring x1e-vt-encoderd "$HELPER" 755
bring org.surfacedarwin.video.plist "$JOB" 644
sync
for n in $NAMES; do
    case $n in *.mbn) at="$DATA/$n" ;; *.plist) at=$JOB ;; *) at=$HELPER ;; esac
    cmp -s "$n" "$at" || stop "$at does not read as it was written"
done
look
echo "PASS: it is there and begins to work with the next start of 27.3-0.3.1 or later"

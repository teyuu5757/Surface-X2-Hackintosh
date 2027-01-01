#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# 27.3-0.5.0. Runs on the Surface, in the macOS of its internal disk: the neural engine for the system's Core ML, on the NPU (npu.sh comes first).
#
#   ane.sh              says what is there
#   ane.sh --install    brings it (as root), for the next start of 27.3-0.5.0 or later
#   ane.sh --remove     takes it away again (as root): Apple's two services come back, and models are calculated as before
#
# Next to it are ane.sums and the five files that it names. They go to these places only:
#   /usr/local/libexec/x1e-npud, x1e-aned     the service that has the NPU, and the one that takes the models
#   /usr/local/bin/x1e-ane-stat               what both have done so far
#   /Library/LaunchDaemons                    their jobs, org.surfacedarwin.npud and .aned
# Beside them the empty file /private/var/db/surface-2076/neural-engine: only with it the driver shows the system a neural engine. And Apple's own
# services com.apple.aned and com.apple.aneuserd, whose names ours take, are switched off by launchctl; their files stay as they are.
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd "$(dirname "$0")" || exit 1
stop() { echo "STOP: $*"; exit 1; }
DATA=/private/var/db/surface-2076 LOCAL=/usr/local JOBS=/Library/LaunchDaemons APPLE="com.apple.aned com.apple.aneuserd"
NAMES="org.surfacedarwin.aned.plist org.surfacedarwin.npud.plist x1e-ane-stat x1e-aned x1e-npud"
SIGN=$DATA/neural-engine
place() { case $1 in *.plist) echo "$JOBS/$1" ;; x1e-ane-stat) echo "$LOCAL/bin/$1" ;; *) echo "$LOCAL/libexec/$1" ;; esac; }
off() { launchctl print-disabled system 2>/dev/null | grep -Eq "\"$1\" => (disabled|true)"; }
look() {
    for n in $NAMES; do at=$(place "$n"); [ -e "$at" ] && echo "  there: $at" || echo "  not there: $at"; done
    [ -e "$SIGN" ] && echo "  there: $SIGN" || echo "  not there: $SIGN"
    for s in $APPLE; do off "$s" && echo "  off: $s" || echo "  on: $s"; done
}

if [ "$1" = --remove ]; then
    [ "$(id -u)" = 0 ] || stop "as root"
    rm -f "$SIGN"
    for n in aned npud; do launchctl bootout "system/org.surfacedarwin.$n" 2>/dev/null; done
    for n in $NAMES; do at=$(place "$n"); rm -f "${at:?}"; done
    for s in $APPLE; do launchctl enable "system/$s" || stop "$s could not be switched on"; done
    look
    echo "PASS: removed; restart the system now, for programs that run still look for a neural engine"
    exit 0
fi
[ "$(sed 's/^[0-9a-f]*  //' ane.sums | sort | tr '\n' ' ')" = "$NAMES " ] || stop "ane.sums names other files"
shasum -a 256 -c ane.sums >/dev/null 2>&1 || stop "the files did not arrive whole"
for n in x1e-ane-stat x1e-aned x1e-npud; do codesign --verify --strict "$n" || stop "$n is not signed"; done
plutil -lint ./*.plist >/dev/null || stop "a job is not good"
echo "the files are whole"
look
[ "$1" = --install ] || exit 0
[ "$(id -u)" = 0 ] || stop "as root"
[ -e "$LOCAL/lib/libcdsprpc.dylib" ] && [ -e "$LOCAL/lib/dsp/libx1e_npu_skel.so" ] || stop "npu.sh comes first"

# Each beside its place first, then in one step.
bring() {   # from, to, mode
    if [ -e "$2" ] && cmp -s "$1" "$2"; then echo "  the same already: $2"; return; fi
    mkdir -p "$(dirname "$2")" && cp "$1" "$2.new" && chown root:wheel "$2.new" && chmod "$3" "$2.new" && mv -f "$2.new" "$2" || { rm -f "$2.new"; stop "$2 could not be brought; the old one is as it was"; }
}
for n in $NAMES; do case $n in *.plist) mode=644 ;; *) mode=755 ;; esac; bring "$n" "$(place "$n")" $mode; done
for s in $APPLE; do launchctl disable "system/$s" && off "$s" || stop "$s could not be switched off; ane.sh --remove takes everything back"; done
: > "$SIGN" && chown root:wheel "$SIGN" && chmod 644 "$SIGN" || stop "$SIGN could not be made"
sync
for n in $NAMES; do cmp -s "$n" "$(place "$n")" || stop "$(place "$n") does not read as it was written"; done
look
echo "PASS: it is there and begins to work with the next start of 27.3-0.5.0 or later"

#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Runs on the Surface, in the macOS of its internal disk: what the NPU needs beside the kernel.
#
#   npu.sh              says what is there
#   npu.sh --install    brings it (as root)
#   npu.sh --remove     takes it away again (as root); the NPU then stays off
#
# Next to it are npu.sums and the files that it names. They go to these places only:
#   /private/var/db/surface-2076    the firmware, which the driver reads; without it the NPU stays off
#   /usr/local/lib/dsp              what runs on the NPU: Qualcomm's shell with its two libraries, and the module that calculates
#   /usr/local/lib, /usr/local/bin  the library for programs, npu-check (does it calculate right?) and x1e-npu-bench (how fast?)
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd "$(dirname "$0")" || exit 1
stop() { echo "STOP: $*"; exit 1; }
DATA=/private/var/db/surface-2076 LOCAL=/usr/local
NAMES="cdsp_dtbs.elf fastrpc_shell_unsigned_3 libc++.so.1 libc++abi.so.1 libcdsprpc.dylib libx1e_npu_skel.so npu-check qccdsp8480.mbn x1e-npu-bench"
place() {   # the place of a file
    case $1 in
        cdsp_dtbs.elf | qccdsp8480.mbn) echo "$DATA/$1" ;;
        *.dylib) echo "$LOCAL/lib/$1" ;;
        npu-check | x1e-npu-bench) echo "$LOCAL/bin/$1" ;;
        *) echo "$LOCAL/lib/dsp/$1" ;;
    esac
}
look() { for n in $NAMES; do at=$(place "$n"); [ -e "$at" ] && echo "  there: $at" || echo "  not there: $at"; done; }

if [ "$1" = --remove ]; then
    [ "$(id -u)" = 0 ] || stop "as root"
    for n in $NAMES; do at=$(place "$n"); rm -f "${at:?}"; done
    look
    echo "PASS: removed"
    exit 0
fi
[ "$(sed 's/^[0-9a-f]*  //' npu.sums | sort | tr '\n' ' ')" = "$NAMES " ] || stop "npu.sums names other files"
shasum -a 256 -c npu.sums >/dev/null 2>&1 || stop "the files did not arrive whole"
for n in libcdsprpc.dylib npu-check x1e-npu-bench; do codesign --verify --strict "$n" || stop "$n is not signed"; done
echo "the files are whole"
look
[ "$1" = --install ] || exit 0
[ "$(id -u)" = 0 ] || stop "as root"

# Each beside its place first, then in one step. The driver reads the firmware only if nobody but root can write it.
bring() {   # from, to, mode
    if [ -e "$2" ] && cmp -s "$1" "$2"; then echo "  the same already: $2"; return; fi
    cp "$1" "$2.new" && chown root:wheel "$2.new" && chmod "$3" "$2.new" && mv -f "$2.new" "$2" || stop "$2 could not be brought; the old one is as it was"
}
for d in "$DATA" "$LOCAL/lib/dsp" "$LOCAL/bin"; do
    [ -d "$d" ] || { mkdir -p "$d" && chown root:wheel "$d" && chmod 755 "$d"; } || stop "$d could not be made"
done
for n in $NAMES; do
    case $n in *.dylib | npu-check | x1e-npu-bench) mode=755 ;; *) mode=644 ;; esac
    bring "$n" "$(place "$n")" $mode
done
sync
for n in $NAMES; do cmp -s "$n" "$(place "$n")" || stop "$(place "$n") does not read as it was written"; done
look
echo "PASS: it is there; the NPU's driver starts it 90 seconds after the next start of the system. Then: sudo npu-check"

#!/bin/sh
# SPDX-License-Identifier: MIT
# Runs on the Surface, in the macOS of its internal disk: the firmware that the NPU's driver needs.
#
#   npu.sh              says what is there
#   npu.sh --install    brings it (as root)
#   npu.sh --remove     takes it away again (as root); the NPU then stays off
#
# Next to it are npu.sums and the two files that it names, from Microsoft's driver package. They go to /private/var/db/surface-2076 only.
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd "$(dirname "$0")" || exit 1
stop() { echo "STOP: $*"; exit 1; }
DATA=/private/var/db/surface-2076 NAMES="cdsp_dtbs.elf qccdsp8480.mbn"
look() { for n in $NAMES; do [ -e "$DATA/$n" ] && echo "  there: $DATA/$n" || echo "  not there: $DATA/$n"; done; }

if [ "$1" = --remove ]; then
    [ "$(id -u)" = 0 ] || stop "as root"
    for n in $NAMES; do rm -f "${DATA:?}/${n:?}"; done
    look
    echo "PASS: removed"
    exit 0
fi
[ "$(sed 's/^[0-9a-f]*  //' npu.sums | sort | tr '\n' ' ')" = "$NAMES " ] || stop "npu.sums names other files"
shasum -a 256 -c npu.sums >/dev/null 2>&1 || stop "the files did not arrive whole"
echo "the files are whole"
look
[ "$1" = --install ] || exit 0
[ "$(id -u)" = 0 ] || stop "as root"

# Each beside its place first, then in one step. The driver reads the firmware only if nobody but root can write it.
bring() {   # from, to
    if [ -e "$2" ] && cmp -s "$1" "$2"; then echo "  the same already: $2"; return; fi
    cp "$1" "$2.new" && chown root:wheel "$2.new" && chmod 644 "$2.new" && mv -f "$2.new" "$2" || stop "$2 could not be brought; the old one is as it was"
}
[ -d "$DATA" ] || { mkdir -p "$DATA" && chown root:wheel "$DATA" && chmod 755 "$DATA"; } || stop "$DATA could not be made"
for n in $NAMES; do bring "$n" "$DATA/$n"; done
sync
for n in $NAMES; do cmp -s "$n" "$DATA/$n" || stop "$DATA/$n does not read as it was written"; done
look
echo "PASS: it is there; the NPU's driver starts it 90 seconds after the next start of the system"

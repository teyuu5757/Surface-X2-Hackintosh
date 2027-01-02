#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
# 27.3-1.2.3. On the Surface, as its owner (sudo asks for nothing there) or as root: reads how the maker has tuned the speakers, in this machine's own Windows, and puts the values where the sound's driver looks for them
# at the next start. The driver that runs now is not asked, and nothing that plays changes.
#
#   install.sh [WINDOWS]     PASS, or why not; then everything is as it was. WINDOWS: a "Windows" folder, if it is not on one of the mounted disks
#   install.sh VALUES        the same without any Windows, from a file that was kept: /private/var/db/surface-2076/factory.dat of this model. A factory.dat beside this script is taken by itself
#   install.sh --remove      takes the values away again
#
# Nothing of the values is shown. surface-factory-sound (FactoryReader.m) lies beside it; build.py makes both. What it reads in Windows is said there.
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
kept=
if [ -f "$1" ]; then kept=$(cd "$(dirname "$1")" && pwd)/$(basename "$1"); fi
cd "$(dirname "$0")" || exit 1
if [ $# = 0 ] && [ -f factory.dat ]; then kept=$PWD/factory.dat; fi
folder=/private/var/db/surface-2076
file=$folder/factory.dat
stop() { echo "STOP: $*"; exit 1; }
root() { if [ "$(id -u)" = 0 ]; then "$@"; else sudo -n "$@"; fi; }
there() { [ "$(stat -f '%u %g %Lp %HT' $file 2>/dev/null)" = "0 0 644 Regular File" ]; }
if [ "$1" = --remove ]; then
    root rm -f $file
    [ ! -e $file ] || stop "the file is still there"
    echo "PASS: removed"; exit 0
fi
[ -x surface-factory-sound ] && codesign --verify --strict surface-factory-sound 2>/dev/null || stop "surface-factory-sound is not here, or not whole"
# The driver reads only what belongs to root and nobody else can write.
[ "$(stat -f '%u %HT' $folder 2>/dev/null)" = "0 Directory" ] || stop "$folder is not there: devices.sh --install first"
new=$(mktemp -d) || stop "no room for a file"
trap 'rm -f "$new/values"; rmdir "$new"' EXIT
trap 'exit 1' INT TERM HUP
if [ -n "$kept" ]; then
    cat "$kept" > "$new/values" 2>/dev/null || stop "the kept values cannot be read"
else
    why=$(./surface-factory-sound read "$new/values" ${1:+"$1"} 2>&1 >/dev/null) || stop "${why#STOP: }"
fi
# The same check as the sound plug-in's (factory_check).
why=$(./surface-factory-sound show "$new/values" 2>&1 >/dev/null) || stop "${why#STOP: }"
if there && cmp -s "$new/values" $file; then echo "PASS: they are there already"; exit 0; fi
root sh -c "umask 022; cp '$new/values' $file.new && chown root:wheel $file.new && chmod 644 $file.new && cmp -s '$new/values' $file.new && mv -f $file.new $file && sync" 2>/dev/null ||
    { root rm -f $file.new; stop "the values could not be put into $folder"; }
there && cmp -s "$new/values" $file || stop "$file is not what was written"
echo "PASS: in place, for the next start"

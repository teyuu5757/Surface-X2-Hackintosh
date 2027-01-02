#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
# 27.3-1.2.0. The values of the speakers' sound on the Surface (drivers/audio/SoundVoice.h); build.sh makes set.sh, old.sh and so on of it.
#   voice.sh set      gives the line in values.txt to the running driver; says whether the sound plug-in takes it. Nothing is heard. Gone after a restart
#   voice.sh old      the old sound, as before 27.3-1.2.0         voice.sh new      the values again, all parts of them
#   voice.sh show     what there is
#   voice.sh read     reads how the maker has tuned the speakers, in this machine's own Windows (its disk has to be mounted), into factory.dat here, and gives it to the running driver. Nothing is switched on
#   voice.sh factory  the maker's sound. It stays so until somebody changes it or until the next start: the control center remembers the choice, and drivers/audio/factory/install.sh puts the values in place for good
#   voice.sh keep     what works now becomes what works after every start: /private/var/db/surface-2076/voice.txt
#   voice.sh forget   takes that file away, and the old sound is back at once
cd "$(dirname "$0")" || exit 1
file=/private/var/db/surface-2076/voice.txt
show() { sysctl -n debug.surface_voice_factory | sed 's/^/the maker: /'; sysctl -n debug.surface_voice_values; echo "debug.surface_voice=$(sysctl -n debug.surface_voice)"; [ ! -e $file ] && echo "after a start: the old sound" || echo "after a start: $(cat $file)"; }
taken() { sysctl -n debug.surface_voice_values | grep -q 'serial=\([1-9][0-9]*\) taken=\1 why=0 '; }
tuned() { sysctl -n debug.surface_voice_factory | grep -q 'serial=\([1-9][0-9]*\) taken=\1 why=0 '; }
parts() { sudo -n sysctl debug.surface_voice="$1" >/dev/null || { echo "REFUSED"; exit 1; }; }
case $1 in
set)
    trap 'sudo -n sysctl debug.surface_voice=0 >/dev/null; echo "broken off"; show; exit 1' INT TERM HUP     # not looked at yet
    sudo -n sysctl debug.surface_voice_values="$(tr -d '\n' < values.txt)" >/dev/null 2>&1 || { echo "REFUSED by the driver, the sound is as it was"; show; exit 1; }
    ./zeros & sleep 1; echo "while it plays: $(sysctl -n debug.surface_voice_values | sed 's/ set=.*//')"; wait
    taken || { parts 0; echo "REFUSED by the sound plug-in, the old sound is back"; show; exit 1; }
    echo "taken"; show;;
old) parts 0; show;;
new)
    now=$(sysctl -n debug.surface_voice_values); taken && [ "$(echo "${now#*set=}" | cut -d' ' -f3-)" = "$(tr -d '\n' < values.txt | cut -d' ' -f3-)" ] || { echo "the driver has other values than values.txt: set.sh first"; exit 1; }
    parts "$(sed -n 's/^1 \([0-9]*\) .*/\1/p' values.txt)"; show;;
show) show;;
read)
    rm -f factory.dat; ./factory/surface-factory-sound read "$PWD/factory.dat" || exit 1
    sudo -n sysctl debug.surface_voice_factory="$(xxd -p factory.dat | tr -d '\n')" >/dev/null 2>&1 || { echo "REFUSED by the driver, the sound is as it was"; show; exit 1; }
    ./zeros
    tuned || { echo "REFUSED by the sound plug-in, the sound is as it was"; show; exit 1; }
    echo "taken, and not switched on"; show;;
factory) tuned || ./zeros; tuned || { echo "there are no values of the maker that the sound plug-in has taken: read.sh first"; exit 1; }; parts 36; show;;
keep)
    all=$(sysctl -n debug.surface_voice_values); line=${all#* set=}      # looked at and kept: the same
    case $(sysctl -n debug.surface_voice) in 32|36) echo "NOT KEPT: the maker's sound is on, and the control center remembers that"; exit 1;; esac
    echo "$all" | grep -q 'serial=\([1-9][0-9]*\) taken=\1 why=0 ' || { echo "NOT KEPT: the sound plug-in has not taken these values"; show; exit 1; }
    case $line in "1 16 "*) echo "NOT KEPT: this is the old sound turned down for a comparison"; exit 1;; "1 "[1-9]*) ;; *) echo "NOT KEPT: the old sound is on"; exit 1;; esac
    printf '%s\n' "$line" | sudo -n sh -c "umask 022; cat > $file.new && chown root:wheel $file.new && chmod 644 $file.new && mv $file.new $file && sync" || { echo "NOT KEPT"; exit 1; }
    show;;
forget) parts 0; sudo -n rm -f $file; [ ! -e $file ] || { echo "THE FILE IS STILL THERE"; show; exit 1; }; show;;
*) echo "voice.sh set|old|new|read|factory|show|keep|forget"; exit 2;;
esac

#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
# 27.3-1.2.0. The values of the speakers' sound on the Surface (drivers/audio/SoundVoice.h); build.sh makes set.sh, old.sh and so on of it.
#   voice.sh set      gives the line in values.txt to the running driver; says whether the sound plug-in takes it. Nothing is heard. Gone after a restart
#   voice.sh old      the old sound, as before 27.3-1.2.0         voice.sh new      the values again, all parts of them
#   voice.sh show     what there is
#   voice.sh keep     what works now becomes what works after every start: /private/var/db/surface-2076/voice.txt
#   voice.sh forget   takes that file away, and the old sound is back at once
cd "$(dirname "$0")" || exit 1
file=/private/var/db/surface-2076/voice.txt
show() { sysctl -n debug.surface_voice_values; echo "debug.surface_voice=$(sysctl -n debug.surface_voice)"; [ ! -e $file ] && echo "after a start: the old sound" || echo "after a start: $(cat $file)"; }
taken() { sysctl -n debug.surface_voice_values | grep -q 'serial=\([1-9][0-9]*\) taken=\1 why=0 '; }
parts() { sudo -n sysctl debug.surface_voice="$1" >/dev/null || { echo "REFUSED"; exit 1; }; }
case $1 in
set)
    sudo -n sysctl debug.surface_voice_values="$(tr -d '\n' < values.txt)" >/dev/null 2>&1 || { echo "REFUSED by the driver, the sound is as it was"; show; exit 1; }
    ./zeros; taken || { parts 0; echo "REFUSED by the sound plug-in, the old sound is back"; show; exit 1; }
    echo "taken"; show;;
old) parts 0; show;;
new) parts "$(sed -n 's/^1 \([0-9]*\) .*/\1/p' values.txt)"; show;;
show) show;;
keep)
    taken || { echo "NOT KEPT: the sound plug-in has not taken these values"; show; exit 1; }
    line=$(sysctl -n debug.surface_voice_values | sed 's/.* set=//')
    case $line in "1 "[1-9]*) ;; *) echo "NOT KEPT: the old sound is on"; exit 1;; esac
    printf '%s\n' "$line" | sudo -n sh -c "umask 022; cat > $file.new && chown root:wheel $file.new && chmod 644 $file.new && mv $file.new $file && sync" || { echo "NOT KEPT"; exit 1; }
    show;;
forget) sudo -n rm -f $file; parts 0; show;;
*) echo "voice.sh set|old|new|show|keep|forget"; exit 2;;
esac

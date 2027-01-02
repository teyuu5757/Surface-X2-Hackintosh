#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
# 27.3-1.2.0. On the Surface, with the user there; build.sh makes whole.sh, short.sh, listen.sh, compare.sh and done.sh of it.
#   sound.sh whole    do both speakers move the same way, how loud is each tone, is it clean: 80 seconds of quiet tones and two rising whistles, each tone at -24 dB of full scale at the most (and what the equaliser adds, 6 at the most), while the
#                     built-in microphones listen. Only figures are printed: the recording stays in the program's memory and ends with it.
#   sound.sh short    the same in half a minute, without the single tones: whether the new values do what they should
#   sound.sh listen   a window with the old and the new sound as A and B, in an order that only this script knows, while the user's own music plays. Prints what was liked; the sound is then as it was before
#   sound.sh compare  the same window with the sound as it is now and the maker's (voice.sh read first). Of two sounds the louder one is liked, so the one as it is now is turned down to the loudness of the maker's while the
#                     window is open. Up to two thirds of the slider they are nearly equal; higher up the limiters work, and then they are not quite
#   sound.sh done     takes the permission for the microphone back
# Beforehand: somebody is logged in and the screen is unlocked. For whole and short: no other sound; the slider of the volume at about the middle, and nobody moves it; the picture not on its head; the room quiet, the machine where it
# usually stands. The system asks once whether SoundCheck may use the microphone: the user answers. If one side stands still or loses frames it stops by itself and says how many there were.
cd "$(dirname "$0")" || exit 1
what=$1; id=org.surfacedarwin.test.soundcheck
[ "$what" != "done" ] || { tccutil reset Microphone $id >/dev/null 2>&1 && echo "the permission for the microphone is taken back" || { echo "tccutil could not take the permission back"; exit 1; }; exit 0; }
case $what in whole|short|listen|compare) ;; *) echo "sound.sh whole|short|listen|compare|done"; exit 2;; esac
ioreg -n Root -d1 | grep -q '"CGSSessionScreenIsLocked"=Yes' && { echo "the screen is locked"; exit 1; }
parts=$(sysctl -n debug.surface_voice 2>/dev/null) || { echo "this version has no debug.surface_voice"; exit 1; }
caffeinate -d -u -t 600 & lit=$!
trap 'pkill -x SoundCheck; kill $lit 2>/dev/null; rm -f said.txt said.err; [ -z "$back" ] || sudo -n sysctl debug.surface_voice=$back >/dev/null' EXIT
trap 'exit 1' INT TERM HUP
rm -f said.txt said.err
if [ "$what" = compare ]; then
    sysctl -n debug.surface_voice_factory 2>/dev/null | grep -q 'serial=\([1-9][0-9]*\) taken=\1 why=0 ' || { echo "the maker's values are not taken: read.sh first"; exit 1; }
    case $parts in 32|36) echo "the maker's sound is on already: old.sh or new.sh first"; exit 1;; esac
    first=$((parts & ~16 | 64)) second=36 words="now factory"
    echo "the slider of the volume best between a third and two thirds: higher up the two are not equally loud"
fi
if [ "$what" = listen ]; then
    new=$(sed -n 's/^1 \([0-9]*\) .*/\1/p' values.txt 2>/dev/null); [ -n "$new" ] && [ "$new" != 0 ] || { echo "no new values to listen to (values.txt)"; exit 1; }
    there=$(sysctl -n debug.surface_voice_values)
    echo "$there" | grep -q 'serial=\([1-9][0-9]*\) taken=\1 why=0 ' || { echo "the values are not taken: set.sh first"; exit 1; }
    [ "$(echo "${there#*set=}" | cut -d' ' -f3-)" = "$(tr -d '\n' < values.txt | cut -d' ' -f3-)" ] || { echo "other values are at work than those in values.txt: set.sh first"; exit 1; }
    first=16 second=$new words="old new"            # 16: the old sound, turned down to the loudness of the new one: the louder of two always seems the better one
fi
if [ -n "$first" ]; then
    back=$parts
    if [ $((RANDOM % 2)) = 0 ]; then A=$first B=$second; else A=$second B=$first; fi
    open -W -n --stdout "$PWD/said.txt" --stderr "$PWD/said.err" SoundCheck.app --args listen & window=$!
    seen=0 turns=0 liked= bad=
    use() { sudo -n sysctl debug.surface_voice="$1" >/dev/null 2>&1 && [ "$(sysctl -n debug.surface_voice)" = "$1" ] || bad=yes; }
    for _ in $(seq 5900); do
        sleep 0.1
        open=yes; kill -0 $window 2>/dev/null || open=        # first, for the last word may come just before it closes
        lines=$(wc -l < said.txt 2>/dev/null || echo 0)
        while [ "$seen" -lt "$lines" ]; do
            seen=$((seen + 1)); line=$(sed -n "${seen}p" said.txt)
            case $line in A) use $A;; B) use $B;; "like "*) liked=${line#like };; esac
            turns=$((turns + 1))
        done
        [ -z "$liked$bad" ] || break
        [ -n "$open" ] || break
    done
    case $liked in A) [ $A = $first ] && liked=${words% *} || liked=${words#* };; B) [ $B = $first ] && liked=${words% *} || liked=${words#* };; same) ;; *) liked=nothing;; esac
    use "$back"; back=
    [ -z "$bad" ] || { echo "NOT GOOD: a switch did not work, so this does not count. debug.surface_voice=$(sysctl -n debug.surface_voice)"; exit 1; }
    echo "liked: $liked   (switched $((turns > 2 ? turns - 2 : 0)) times; the sound is as it was before the window, debug.surface_voice=$parts)"
    exit 0
fi
case $parts in 32|36) echo "the maker's sound is on, and what is measured through it fits nothing: old.sh or new.sh first"; exit 1;; esac
uptime | sed 's/.*up/up/'; echo "debug.surface_voice=$parts"
if [ "$what" = short ]; then open -W -n --stdout "$PWD/said.txt" --stderr "$PWD/said.err" SoundCheck.app --args short; else open -W -n --stdout "$PWD/said.txt" --stderr "$PWD/said.err" SoundCheck.app; fi
cat said.txt
sysctl -n debug.surface_voice_values
grep -q "^check done" said.txt || { echo "IT HAS NOT ENDED WELL. The permission for the microphone stays for the next time; done.sh takes it back"; head -c 600 said.err; exit 1; }

#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
# varypower.sh lock|desk [SECONDS, 25]: what the display takes at a fixed 120 Hz and with a refresh that follows what is shown (debug.surface_follow), on the
# charger, by the chip's own counters (debug.surface_power). The same picture each time, in turns, so that warmth does not count for one of them. No sound.
#   lock    whatever is on the lit screen now: on the lock screen that is the moving wallpaper. Three minutes
#   desk    the desktop as it stands, and then a small window of our own in which a bar moves with 24, 30, 60 and 120 pictures in a second (varyshow beside
#           this file). Somebody has to be logged in, and nothing else should move. Ten minutes
# The switches are as they were at the end, also when a part fails. Milliwatts, the mean of each time.
cd "$(dirname "$0")" || exit 1
power=debug.surface_power; follow=debug.surface_follow; still=debug.surface_still; seconds=${2:-25}; pid=""
of() { tr ' ' '\n' | sed -n "s/^$1=//p"; }
found=$(sysctl -n $follow 2>/dev/null) || { echo "$follow is not there"; exit 1; }
stood=$(sysctl -n $still)
[ "$(sysctl -n $power 2>/dev/null | of on)" = 1 ] || sudo -n sysctl $power=1 >/dev/null || { echo "the counters are not on"; exit 1; }
set_() { sudo -n sysctl "$1=$2" >/dev/null || echo "$1=$2 was not taken"; }
caffeinate -d -u -t 900 & lit=$!
trap 'kill $lit 2>/dev/null; [ -n "$pid" ] && kill $pid 2>/dev/null; set_ $follow $((found > 0)); set_ $still $((stood > 0)); echo "at the end: $follow $(sysctl -n $follow), $still $(sysctl -n $still)"' EXIT
# The first time in a start it is proven. Below zero: this start does without it.
set_ $follow 1
for _ in $(seq 20); do sleep 0.5; now=$(sysctl -n $follow); [ "$now" != 0 ] && break; done
echo "the switch says $now"; sudo -n dmesg | grep "the refresh" | tail -2 | cut -c1-240
[ "$now" -gt 0 ] || exit 1
take() {
  local line n
  sysctl -n $power >/dev/null; sleep "$seconds"; line=$(sysctl -n $power)
  printf '%-34s' "$1"
  for n in sys soc gpu mmcx infra dram ms; do printf ' %s %s' $n "$(v=$(echo "$line" | of $n); echo "${v:--}")"; done
  printf '  switch %s heat %s\n' "$(sysctl -n $follow)" "$(sysctl -n debug.surface_heat 2>/dev/null)"
}
# At 120 Hz a still picture stays at 120 Hz, too.
way() { case $1 in fixed) set_ $still 0; set_ $follow 0;; still) set_ $follow 0; set_ $still 1;; follows) set_ $still 1; set_ $follow 1;; esac; sleep 4; }
turns() { local w; for w in $2; do way "$w"; take "$1, $w"; done; }
case $1 in
lock) turns "the screen as it is" "fixed follows fixed follows";;
desk)
  turns "nothing moves" "fixed still follows fixed"
  for hz in 24 30 60 120; do
    ./varyshow $hz 400 & pid=$!; sleep 3
    turns "$hz pictures" "fixed follows fixed"
    kill $pid 2>/dev/null; wait $pid 2>/dev/null; pid=""
  done;;
*) echo "varypower.sh lock|desk [SECONDS]"; exit 2;;
esac
sleep 31        # the counters are told every half minute
ioreg -rd1 -c IOResources 2>/dev/null | grep -o '"SurfaceFollow[A-Za-z0-9]*" = [0-9]*' | awk '{gsub(/"/,""); v=$3; printf "%s %d %d\n", $1, v%4294967296, int(v/4294967296)}'

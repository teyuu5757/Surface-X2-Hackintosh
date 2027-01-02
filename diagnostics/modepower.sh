#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
# modepower.sh modes|gpu|films: what the three performance modes take, by the chip's own counters (debug.surface_power), on the charger. No window, no sound.
#   modes     each mode at rest and with all processors at work, 30 s each. Under five minutes
#   gpu       each mode with the GPU at work (gpuwork beside this file), and the highest clock that was seen. A minute and a half
#   films     balanced, saver, balanced once more: no film, then films of our own at their own speed (filmpower and *.mov beside this file). Under six minutes
# The mode that it finds is set again at the end, also when a part fails. Milliwatts, the mean of each time.
cd "$(dirname "$0")" || exit 1
power=debug.surface_power; mode=debug.surface_mode; pids=""
of() { tr ' ' '\n' | sed -n "s/^$1=//p"; }
title() { case $1 in 0) echo balanced;; 1) echo saver;; 2) echo performance;; esac; }
found=$(sysctl -n $mode 2>/dev/null | of wanted); [ -n "$found" ] || { echo "$mode is not there"; exit 1; }
[ "$(sysctl -n $power 2>/dev/null | of on)" = 1 ] || sudo -n sysctl $power=1 >/dev/null || { echo "the counters are not on"; exit 1; }
stop() { [ -n "$pids" ] && kill $pids 2>/dev/null; wait 2>/dev/null; pids=""; }
trap 'stop; sysctl $mode=$found >/dev/null; echo "mode at the end: $(sysctl -n $mode)"' EXIT
trap 'exit 1' INT TERM HUP
turn() { sysctl $mode="$1" >/dev/null || echo "mode $1 was not taken"; sleep 1; echo "-- $(title "$1"): $(sysctl -n $mode)"; }
# LABEL SECONDS [clock]: with "clock" the GPU's clock is looked at every two seconds, and the highest is written down.
take() {
  local line n top=0 now i
  sysctl -n $power >/dev/null
  if [ "$3" = clock ]; then
    for i in $(seq $(($2 / 2))); do sleep 2; now=$(sysctl -n debug.surface_gpu_now | of mhz); [ "${now:-0}" -gt $top ] && top=$now; done
  else sleep "$2"; fi
  line=$(sysctl -n $power); printf '%-26s' "$1"
  for n in sys soc cl0 cl1 gpu mmcx infra dram wlan ms; do printf ' %s %s' $n "$(v=$(echo "$line" | of $n); echo "${v:--}")"; done
  printf '  heat %s%s\n' "$(sysctl -n debug.surface_heat 2>/dev/null)" "$([ "$3" = clock ] && echo "  highest GPU clock $top MHz, may have $(sysctl -n debug.surface_gpu_now | of top)")"
}
case $1 in
modes)
  for m in 0 1 2; do
    turn $m; sleep 20; take "rest" 30
    for _ in $(seq "$(sysctl -n hw.ncpu)"); do yes >/dev/null & pids="$pids $!"; done
    sleep 8; take "all processors" 30; stop
  done;;
gpu)
  for m in 0 1 2; do turn $m; ./gpuwork 30 & pids=$!; sleep 8; take "the GPU" 20 clock; wait $pids; pids=""; done;;
films)
  ./filmpower play 1080p30.mov 2 || exit 1          # the unit is started, and stays so: then "no film" is the same in every mode
  for m in 0 1 0; do
    turn $m; sleep 10; take "no film" 20
    for f in $([ "$m$again" = 01 ] && echo 4k60 || echo 1080p30 1080p60 4k30 4k60); do
      ./filmpower play $f.mov 28 & pids=$!; sleep 6; take "$f" 20 clock; wait $pids; pids=""
    done
    again=1
  done;;
*) echo "modepower.sh modes|gpu|films"; exit 2;;
esac

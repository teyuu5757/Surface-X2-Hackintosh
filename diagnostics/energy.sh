#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
# energy.sh loads      on the Surface, on the charger: what the chip counts of its energy (debug.surface_power) at rest, with all processors, and with the GPU, 30 s each. Three and a half minutes.
# energy.sh battery    the same beside the battery's own gauge. Only when the machine runs from the battery: pull the plug first. As long.
# The first use in a start turns the counters on, as root; each place is on the disk before it is read (/private/var/log/surface-power-VERSION.txt), so if the machine ends by it
# the address is the last word there. They stay on until the next start. gpuwork (gpuwork.m) has to lie beside this file; without it the GPU's part is left out.
cd "$(dirname "$0")" || exit 1
name=debug.surface_power; T=${T:-30}; pids=""
say() { sysctl -n $name; }
# The value of NAME in the line that comes in.
of() { tr ' ' '\n' | sed -n "s/^$1=//p"; }
stop() { [ -n "$pids" ] && kill $pids 2>/dev/null; wait 2>/dev/null; pids=""; }
trap 'stop; exit 1' INT TERM
last() { echo "last step on the disk: $(cat "$(ls -t /private/var/log/surface-power-*.txt 2>/dev/null | head -1)" 2>/dev/null)"; }
first=$(say 2>/dev/null) || { echo "$name is not there: this version has no such counters"; exit 1; }
if [ "$(echo "$first" | of on)" != 1 ]; then
  sudo -n sysctl $name=1 || { echo "not turned on: $(say)"; last; exit 1; }
fi
echo "on: $(say)"
# Milliwatts from the battery, the mean of a look every 3 s for SECONDS. A current out of it is written as 2^64 less it: 20 digits, too many for awk. 709551616: the last nine of 2^64.
gauge() {
  local n=0 w=0 a v end=$(( $(date +%s) + $1 ))
  while [ "$(date +%s)" -lt $end ]; do
    read -r a v <<<"$(ioreg -rn AppleSmartBattery -w0 | awk '/"InstantAmperage" = /&&!/{/{a=$NF} /"Voltage" = /&&!/{/{v=$NF} END{if (length(a) == 20) b = 709551616 - substr(a, 12); else b = -a; printf "%d %d", b, v}')"
    [ "$a" -gt 50 ] && { n=$((n+1)); w=$((w+a*v/1000)); }
    sleep 3
  done
  [ $n -gt 0 ] && echo "$((w/n)) mW ($n looks)" || echo "nothing: it runs from the charger"
}
# One look before and one after, so the figures are the mean of the time between: 15 s to settle, then T.
take() {
  local from="" to=""
  sleep 15; say >/dev/null
  if [ "$mode" = battery ]; then from=$(gauge "$T"); else sleep "$T"; fi
  to=$(say)
  echo "== $1, $(( $(echo "$to" | of ms) / 1000 )) s: ${to#* ms=* }"
  [ "$mode" = battery ] && echo "   the battery's gauge: $from"
  echo "   $(sysctl -n debug.surface_gpu_now 2>/dev/null)"
}
mode=${1:-loads}
if [ "$mode" != loads ] && [ "$mode" != battery ]; then echo "energy.sh loads | battery"; exit 2; fi
take "at rest"
for _ in $(seq "$(sysctl -n hw.ncpu)"); do yes >/dev/null & pids="$pids $!"; done
take "all processors"; stop
if [ -x ./gpuwork ]; then ./gpuwork $((T + 20)) & pids=$!; take "the GPU"; wait "$pids"; pids=""; fi
take "at rest again"
last

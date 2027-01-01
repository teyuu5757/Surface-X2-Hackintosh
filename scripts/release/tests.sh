#!/bin/zsh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Every unit test, each file and each GPU test in a process of its own.
# With a candidate's folder as $1 the tests of its firmware run too.
cd ${0:A:h:h:h}
setopt null_glob
logs=$(mktemp -d)
[[ -n ${1:-} ]] && export SURFACE_M7_FIRMWARE=$PWD/${1#$PWD/}/firmware
run() { local name=$1 dir=$2; shift 2; (cd $dir; python3 -B "$@" > $logs/$name.txt 2>&1; echo $? > $logs/$name.rc) & }
for f in tests/*/test_*.py; do
  case $f in
    tests/gpu/test_gpu.py) for t in $(sed -n 's/^    def \(test_[a-z0-9_]*\).*/\1/p' $f); do run gpu-$t tests/gpu -m unittest test_gpu.AdrenoTests.$t; done ;;
    tests/boot/*) run boot-${f:t:r} . $f ;;       # upstream's, a plain script
    tests/installer/*) run installer-${f:t:r} . $f ;;
    *) run ${f:h:t}-${f:t:r} ${f:h} -m unittest ${f:t:r} ;;
  esac
done
wait
bad=0
for f in $logs/*.rc; do
  t=${f%.rc}.txt
  if [[ $(<$f) == 0 ]]; then echo "ok   ${f:t:r} $(grep -a '^Ran' $t)"; else echo "FAIL ${f:t:r}"; grep -aE 'Error|error:|assert|Expired' $t | head -5; bad=1; fi
done
exit $bad

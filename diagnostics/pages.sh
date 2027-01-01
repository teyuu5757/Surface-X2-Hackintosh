#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
# The tests for a change of the kernel's pages, one after the other, for pages of 4 KB and of 16 (kernel/patches/surface-desktop/0038). Nothing stays.
#   pages.sh [quick] [GB]       quick: for the emulator, a few seconds each and no times. GB: how much fill writes and reads back.
# Beside it lie pages-4k and pages-16k (pages.c with -DPAGE=4096 and 16384), forget, sharedfile, changedpage, fill and smallwork, built from the files of these names
# with clang -arch arm64 -O2. tests/system/run_internal.py off WORK pages does all this in the emulator. Each test says PASS or WRONG by itself.
cd "$(dirname "$0")" || exit 1
quick=; [ "$1" = quick ] && { quick=1; shift; }
k=$(($(sysctl -n hw.pagesize) / 1024)); g=${1:-6}
sysctl kern.bootargs | grep -o "surface-pages=[^ ]*"; sudo -n dmesg 2>/dev/null | grep "Surface: pages of" | tail -1
sysctl hw.pagesize vm.pagesize; vm_stat | head -2; sysctl -n hw.memsize hw.memsize_usable 2>/dev/null
say() { echo "== $(date +%T) $*"; }
say "memory of programs, fork, copies, rights"; ./pages-${k}k ${quick:+20 4} 2>&1; echo "ended $?"
say "addresses that every core has to forget"; ./forget ${quick:+20} 2>&1; echo "ended $?"
say "a file that two programs share"; if [ $quick ]; then ./sharedfile 200 .; else ./sharedfile 3000 .; fi 2>&1; echo "ended $?"
say "a changed page in a signed program"; ./changedpage . 2>&1; echo "ended $?"
say "$g GB written and read back"; ./fill $g 2>&1 | tail -3; sysctl vm.swapusage; vm_stat | grep -i "compress\|swap"
[ $quick ] || { say "times"; for w in syscall fault stat open pipe thread exec; do ./smallwork $w 1; done; }
say end

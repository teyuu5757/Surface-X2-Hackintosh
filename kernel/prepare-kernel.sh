#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Stage from immutable Git objects. Never patch a reference or the EL1 tree.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DVM="${DVM_DIR:-$ROOT/refs/Droid-VM_macOS-DroidVM}"
OUT="$ROOT/build/surface-m2/kernel-el2"
M5=0
DESKTOP=0
M4=0
M3=0
ROOT_TEST=0
CHECKPOINT=0
case "${1:-}" in
  --checkpoint-test) CHECKPOINT=1; OUT="$OUT-checkpoint"; shift ;;
  --m5) M5=1; M4=1; ROOT_TEST=1; OUT="$ROOT/build/surface-m5/kernel-el2"; shift ;;
  --m4) M4=1; ROOT_TEST=1; OUT="$ROOT/build/surface-m4/kernel-el2"; shift ;;
  --m3) M3=1; ROOT_TEST=1; OUT="$ROOT/build/surface-m3/kernel-el2"; shift ;;
  --kc-test) ROOT_TEST=1; OUT="$OUT-kc"; shift ;;
  --root-test) ROOT_TEST=1; OUT="$OUT-root"; shift ;;
esac
if [ "$M5" -eq 1 ] && [ "${X1E_KC_PROFILE:-legacy}" = 26C60 ]; then
  DESKTOP=1
  OUT="$ROOT/build/surface-m5/26C60/kernel-el2"
fi
XNU="${1:-$DVM/out/k27/xnu}"
PATCH="$ROOT/kernel/patches/surface-el2"
K27_TREE=e023dd3da56fbd707c3fd179b029482ee0741be3
[ "$#" -le 1 ] || { echo "usage: $0 [--root-test|--kc-test|--m3|--m4|--m5|--checkpoint-test] [k27-git-tree]" >&2; exit 2; }
[ ! -e "$OUT" ] && [ ! -L "$OUT" ] || { echo "Keep or move existing $OUT before staging a new copy." >&2; exit 1; }
[ -d "$XNU/osfmk" ] && [ "$(git -C "$XNU" rev-parse 'HEAD^{tree}')" = "$K27_TREE" ] || {
  echo "Expected macOS-DroidVM k27 tree $K27_TREE in $XNU" >&2
  exit 1
}
mkdir -p "$(dirname "$OUT")"
STAGE="$(mktemp -d "$OUT.tmp.XXXXXXXX")"
trap 'rm -rf "$STAGE"' EXIT
mkdir "$STAGE/xnu" "$STAGE/platform"
git -C "$XNU" archive "$K27_TREE" | tar -xf - -C "$STAGE/xnu"
for ref in ArmCpu:1951cc8444b340d7d8879e9418220cf29eb711d7 ArmDTPlatform:0d544705c2e89725caabc0542bb96bc8febd8c70; do
  name="${ref%%:*}"
  src="$ROOT/refs/UniXNU_$name"
  if ! git -C "$src" cat-file -e "${ref#*:}^{commit}" 2>/dev/null; then
    src="$DVM/out/x12377/un/drivers/$name"
  fi
  mkdir "$STAGE/platform/$name"
  git -C "$src" archive "${ref#*:}" | tar -xf - -C "$STAGE/platform/$name"
done
# Only the early boot subset. No X1E fixed display addresses or peripheral patches.
for patch in 0001-x1e-bcm2837-16cpus-aff2-bootstrap 0002-x1e-psci-halt-and-reset-after \
             0005-x1e-4k-small-layout-va-budget 0031-x1e-ccidx-cache-geometry; do
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/xnu-x1e/$patch.patch"
done
patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0001-native-el2.patch"
patch -F 0 -s -p1 -d "$STAGE/platform/ArmCpu" < "$PATCH/0002-armcpu-el2.patch"
patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0003-arm-init-checkpoints.patch"
patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0004-crypto-checkpoints.patch"
patch -F 0 -s -p1 -d "$STAGE/platform/ArmCpu" < "$PATCH/0005-armcpu-boot-irq.patch"
if [ "$CHECKPOINT" -eq 1 ]; then
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0008-console-checkpoint.patch"
  cp "$ROOT/kernel/checkpoint.inc" "$STAGE/xnu/bsd/kern/"
elif [ "$ROOT_TEST" -eq 1 ]; then
  for patch in 0009-x1e-mockfs-n4kroot-for-stage1-ramdisk 0044-x1e-mockfs-small-typenum; do
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/xnu-x1e/$patch.patch"
  done
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0006-readonly-root-test.patch"
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0007-md0-no-iomedia.patch"
  cp "$ROOT/kernel/root_test.inc" "$STAGE/xnu/bsd/kern/"
fi
if [ "$M3" -eq 1 ]; then
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-observe/0001-observe-wait4.patch"
fi
if [ "$M4" -eq 1 ]; then
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/xnu-x1e/0034-x1e-inner-shareable-normal-memory.patch"
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-smp/0001-secondary.patch"
  patch -F 0 -s -p1 -d "$STAGE/platform/ArmCpu" < "$ROOT/kernel/patches/surface-smp/0002-armcpu.patch"
  cp "$ROOT/platform/smp/secondary.inc" "$STAGE/xnu/osfmk/arm64/"
  cp "$ROOT/platform/smp/surface_m4.inc" "$STAGE/xnu/bsd/kern/"
fi
if [ "$M5" -eq 1 ]; then
  # The graphics dependency closure imports two RTBuddy logging symbols.
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/xnu-x1e/0010-x1e-rtbuddy-coprocessor-log-stubs.patch"
  if [ "$DESKTOP" -eq 1 ]; then
    # Use the original X1E macOS compatibility patches on the Surface EL2 tree.
    for patch in 0015-x1e-aks-and-scrd-standin 0016-x1e-preboot-mount-sip-and-vnodes \
                 0017-x1e-macos27-syscalls-and-amfi-bypass 0020-x1e-platform-serial-string \
                 0022-x1e-deny-exec-stand-in 0027-x1e-user-16k-va-alignment \
                 0033-x1e-commpage-crypto-from-isar0 0039-x1e-necp-signing-id-without-appid \
                 0040-x1e-ane-user-chip-id 0041-x1e-26c60-launch-constraints \
                 0042-x1e-enable-config-volfs 0043-x1e-dev-no-assertions; do
      patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/xnu-x1e/$patch.patch"
    done
    # 27.3-0.7.1: programs' threads may read what they have just written before it has left the store buffer, as on every Mac (0032); the user
    # interface's threads go first (0024); caches and the clock of an idle processor (0025); each processor's load for the drivers (0037).
    # 27.3-0.7.4: what goes to the console is kept for the disk's driver, which writes it down when the kernel has crashed (0019, LastWords.h).
    for patch in 0014-x1e-panic-without-region-reaches-reset 0019-x1e-klog-ring-and-flush-hook 0024-x1e-ui-critical-tg-and-strict-timers 0025-x1e-arm64-hotpath-cache-idle 0032-x1e-user-ssbs-default \
                 0037-x1e-export-per-cpu-load-ticks; do
      patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/xnu-x1e/$patch.patch"
    done
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0001-page-size-in-a-sandbox.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0002-launchd-ends-with-the-machine.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0003-work-over-groups-of-cores.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0004-preferred-cores-without-the-edge-scheduler.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0005-the-type-of-one-hook-of-EndpointSecurity.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0006-swap-files-on-the-data-volume.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0008-more-room-for-compressed-memory.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0009-the-text-console-moves-by-a-quarter-of-the-screen.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0010-all-cores-check-a-signed-file.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0011-the-cores-forget-a-range-of-addresses-at-once.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0012-a-processor-that-waits-keeps-its-cache.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0013-a-processor-waits-by-itself.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0014-the-persona-of-an-audit-token.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0015-a-processor-that-waits-long-rests-deeper.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0016-a-read-of-the-clock-that-waits-by-itself.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0017-the-memory-that-is-installed.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0018-the-kernel-loads-ahead-of-a-store-too.patch"
    # 27.3-0.9.37: suspend-to-idle of Guoguang's, then what is different on this machine.
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/xnu-x1e/0038-x1e-s2idle-system-sleep.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0019-sleep-with-a-processor-on-guard.patch"
    patch -F 0 -s -p1 -d "$STAGE/platform/ArmCpu" < "$ROOT/kernel/patches/surface-desktop/0020-armcpu-quiet-lines.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0021-every-driver-hears-its-change-is-done.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0022-a-queue-s-holder-is-named-not-woken.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0023-what-programs-ask-for-and-are-refused.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0024-the-other-cores-are-told-only-what-they-need.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0025-one-fault-prepares-16-KB-of-new-memory.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0027-the-accounts-of-time-without-atomic-instructions.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0028-the-text-of-a-start-is-painted-quickly.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0029-a-compressed-file-is-checked-when-it-is-used.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0030-a-signed-block-is-read-as-a-whole.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0031-a-processor-that-works-after-a-pause-says-so.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0032-and-64-KB-of-a-picture.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0033-a-wait-of-a-few-microseconds-is-no-sleep.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0034-parent-and-child-copy-pages-without-sleeping.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0035-the-shared-region-is-attached-table-by-table.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0036-memory-beside-the-window.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0038-pages-of-16-KB-on-tables-of-4-KB.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0040-a-window-for-exactly-these-pieces.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0041-a-pager-is-found-without-comparing-a-block-with-itself.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0042-debugging-lines-look-at-the-start-line-once.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0043-what-is-said-of-a-tcp-connection-is-16-bytes-longer.patch"
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0044-a-program-that-is-started-says-so.patch"
    # Reproduce the upstream platform RTC/power preparation before its X1E patches.
    for patch in ArmDTPlatform-pl030-rtc ArmDTPlatform-power-hierarchy; do
      git -C "$ROOT/refs/Droid-VM_macOS-DroidVM" show "68afa90f8a39b41d1dfbfc30572a0a3b71986007:patches/drivers/$patch.patch" |
        patch -F 0 -s -p1 -d "$STAGE/platform/ArmDTPlatform"
    done
    for patch in ArmDTPlatform-x1e-rtc-clock ArmDTPlatform-x1e-services; do
      patch -F 0 -s -p1 -d "$STAGE/platform" < "$ROOT/kernel/patches/drivers/$patch.patch"
    done
  fi
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-apfs/0001-apfs-root-observation.patch"
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-apfs/0002-apfs-volume-roles.patch"
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-apfs/0003-kernel-data-update.patch"
  if [ "$DESKTOP" -eq 1 ]; then
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-apfs/0004-desktop-preboot.patch"
    # After 0002 of these, which changes the same configuration.
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0007-the-options-of-a-mac.patch"
    # And this one after that, for the same reason.
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/kernel/patches/surface-desktop/0026-without-the-counters-of-a-kernel-developer.patch"
  fi
  cp "$ROOT/kernel/surface_m5.inc" "$STAGE/xnu/bsd/kern/"
fi
cp "$ROOT/kernel/surface_el2_entry.inc" "$STAGE/xnu/osfmk/arm64/"
printf '%s\n' "$K27_TREE" > "$STAGE/k27.tree"
# What collection.py compares before it builds: a patch that came later is not in this tree.
(cd "$ROOT" && find kernel/patches -name '*.patch' | LC_ALL=C sort | xargs sha256sum) > "$STAGE/patches.sum"
mv "$STAGE" "$OUT"
echo "Staged k27 + Surface EL2 in $OUT"

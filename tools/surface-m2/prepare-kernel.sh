#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Stage from immutable Git objects. Never patch a reference or the EL1 tree.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DVM="${DVM_DIR:-$ROOT/refs/Droid-VM_macOS-DroidVM}"
OUT="$ROOT/build/surface-m2/kernel-el2"
M5=0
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
XNU="${1:-$DVM/out/k27/xnu}"
PATCH="$ROOT/patches/xnu-surface-m2"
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
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/patches/xnu-x1e/$patch.patch"
done
patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0001-native-el2.patch"
patch -F 0 -s -p1 -d "$STAGE/platform/ArmCpu" < "$PATCH/0002-armcpu-el2.patch"
patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0003-arm-init-checkpoints.patch"
patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0004-crypto-checkpoints.patch"
patch -F 0 -s -p1 -d "$STAGE/platform/ArmCpu" < "$PATCH/0005-armcpu-boot-irq.patch"
if [ "$CHECKPOINT" -eq 1 ]; then
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0008-console-checkpoint.patch"
  cp "$ROOT/tools/surface-m2/checkpoint.inc" "$STAGE/xnu/bsd/kern/"
elif [ "$ROOT_TEST" -eq 1 ]; then
  for patch in 0009-x1e-mockfs-n4kroot-for-stage1-ramdisk 0044-x1e-mockfs-small-typenum; do
    patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/patches/xnu-x1e/$patch.patch"
  done
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0006-readonly-root-test.patch"
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$PATCH/0007-md0-no-iomedia.patch"
  cp "$ROOT/tools/surface-m2/root_test.inc" "$STAGE/xnu/bsd/kern/"
fi
if [ "$M3" -eq 1 ]; then
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/patches/xnu-surface-m3/0001-observe-wait4.patch"
fi
if [ "$M4" -eq 1 ]; then
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/patches/xnu-x1e/0034-x1e-inner-shareable-normal-memory.patch"
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/patches/xnu-surface-m4/0001-secondary.patch"
  patch -F 0 -s -p1 -d "$STAGE/platform/ArmCpu" < "$ROOT/patches/xnu-surface-m4/0002-armcpu.patch"
  cp "$ROOT/tools/surface-m4/secondary.inc" "$STAGE/xnu/osfmk/arm64/"
  cp "$ROOT/tools/surface-m4/surface_m4.inc" "$STAGE/xnu/bsd/kern/"
fi
if [ "$M5" -eq 1 ]; then
  # The graphics dependency closure imports two RTBuddy logging symbols.
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/patches/xnu-x1e/0010-x1e-rtbuddy-coprocessor-log-stubs.patch"
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/patches/xnu-surface-m5/0001-apfs-root-observation.patch"
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/patches/xnu-surface-m5/0002-apfs-volume-roles.patch"
  patch -F 0 -s -p1 -d "$STAGE/xnu" < "$ROOT/patches/xnu-surface-m5/0003-kernel-data-update.patch"
  cp "$ROOT/tools/surface-m5/surface_m5.inc" "$STAGE/xnu/bsd/kern/"
fi
cp "$ROOT/tools/surface-m2/surface_el2_entry.inc" "$STAGE/xnu/osfmk/arm64/"
printf '%s\n' "$K27_TREE" > "$STAGE/k27.tree"
mv "$STAGE" "$OUT"
echo "Staged k27 + Surface EL2 in $OUT"

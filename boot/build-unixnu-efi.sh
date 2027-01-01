#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_ROOT="$ROOT_DIR/build/edk2-env"
OUT_EFI="$ROOT_DIR/build/efi"
ROOT_TEST=0
PID1_TEST=0
HCR_SUFFIX=""
M3=0
M4=0
M5=""
M5_ROOT="$ROOT_DIR/build/surface-m5"
M5_DESKTOP=0
HEADER="$ROOT_DIR/build/surface-m2/kc-test/SurfacePid1.h"
case "${1:-}" in
  "") ;;
  --surface-m3|--surface-m4|--surface-m5|--surface-m5-virt|--surface-m5-virt-apfs|--surface-m5-virt-data|--surface-m5-virt-aes-probe|--surface-m5-virt-aes-compat|--surface-m5-storage|--surface-m5-storage-urs1|--surface-m6-sam)
    [[ "$#" == 1 ]] || exit 2
    M3=1
    BUILD_ROOT="$ROOT_DIR/build/surface-m2/edk2-env"
    OUT_EFI="$ROOT_DIR/build/surface-m3/efi"
    HEADER="$ROOT_DIR/build/surface-m3/SurfacePid1.h"
    if [[ "$1" != --surface-m3 ]]; then
      M4=1
      OUT_EFI="$ROOT_DIR/build/surface-m4/efi"
      if [[ "$1" == --surface-m5* || "$1" == --surface-m6-sam ]]; then
        M5=surface
        if [[ "$1" == --surface-m6-sam ]]; then
          [[ "${X1E_KC_PROFILE:-}" == 26C60 ]] || { echo "M6.1 requires 26C60" >&2; exit 2; }
          M5=storage-urs1-sam
        fi
        if [[ "$1" == --surface-m5-virt ]]; then M5=virt; fi
        if [[ "$1" == --surface-m5-virt-apfs ]]; then M5=virt-apfs; fi
        if [[ "$1" == --surface-m5-virt-data ]]; then M5=virt-data; fi
        if [[ "$1" == --surface-m5-virt-aes-probe ]]; then M5=virt-aes-probe; fi
        if [[ "$1" == --surface-m5-virt-aes-compat ]]; then M5=virt-aes-compat; fi
        if [[ "$1" == --surface-m5-storage ]]; then M5=storage; fi
        if [[ "$1" == --surface-m5-storage-urs1 ]]; then M5=storage-urs1; fi
        OUT_EFI="$ROOT_DIR/build/surface-m5/$M5/efi"
      fi
    fi
    ROOT_TEST=1
    PID1_TEST=1
    ;;
  --surface-m2)
    BUILD_ROOT="$ROOT_DIR/build/surface-m2/edk2-env"
    OUT_EFI="$ROOT_DIR/build/surface-m2/efi"
    if [[ "$#" == 2 && "$2" == --root-test ]]; then
      ROOT_TEST=1
      OUT_EFI="$OUT_EFI-root"
    elif [[ "$#" == 2 && ( "$2" == --pid1-test || "$2" == --pid1-hcr-test ) ]]; then
      ROOT_TEST=1
      PID1_TEST=1
      if [[ "$2" == --pid1-hcr-test ]]; then HCR_SUFFIX="-hcr"; fi
      OUT_EFI="$OUT_EFI-pid1$HCR_SUFFIX"
    elif [[ "$#" != 1 ]]; then
      echo "usage: $0 --surface-m2 [--root-test|--pid1-test|--pid1-hcr-test]" >&2
      exit 2
    fi
    ;;
  *) echo "usage: $0 [--surface-m2|--surface-m3|--surface-m4|--surface-m5|--surface-m5-virt|--surface-m5-virt-apfs|--surface-m5-virt-data|--surface-m5-virt-aes-probe|--surface-m5-virt-aes-compat|--surface-m5-storage|--surface-m5-storage-urs1|--surface-m6-sam]" >&2; exit 2 ;;
esac
if [[ -n "$M5" && "${X1E_KC_PROFILE:-legacy}" == 26C60 ]]; then
  [[ "$M5" == virt-apfs || "$M5" == storage || "$M5" == storage-urs1 || "$M5" == storage-urs1-sam ]] || {
    echo "26C60 desktop requires --surface-m5-virt-apfs, --surface-m5-storage or --surface-m5-storage-urs1" >&2
    exit 2
  }
  M5_DESKTOP=1
  M5_ROOT="$M5_ROOT/26C60"
  OUT_EFI="$M5_ROOT/$M5/efi"
fi
EDK2_DIR="$BUILD_ROOT/mu_basecore"
SRC_STAGE="$BUILD_ROOT/src"
WORK_DIR="$BUILD_ROOT/work"
if [ "$M5_DESKTOP" = 1 ]; then
  SRC_STAGE="$BUILD_ROOT/src-m5-26C60-$M5"
  WORK_DIR="$BUILD_ROOT/work-m5-26C60-$M5"
elif [ -n "$M5" ]; then
  SRC_STAGE="$BUILD_ROOT/src-m5-$M5"
  WORK_DIR="$BUILD_ROOT/work-m5-$M5"
elif [ "$M4" = 1 ]; then
  SRC_STAGE="$BUILD_ROOT/src-m4"
  WORK_DIR="$BUILD_ROOT/work-m4"
elif [ "$M3" = 1 ]; then
  SRC_STAGE="$BUILD_ROOT/src-m3"
  WORK_DIR="$BUILD_ROOT/work-m3"
elif [ "$PID1_TEST" = 1 ]; then
  SRC_STAGE="$BUILD_ROOT/src-pid1$HCR_SUFFIX"
  WORK_DIR="$BUILD_ROOT/work-pid1$HCR_SUFFIX"
elif [ "$ROOT_TEST" = 1 ]; then
  SRC_STAGE="$BUILD_ROOT/src-root"
  WORK_DIR="$BUILD_ROOT/work-root"
fi
JOBS="$(nproc 2>/dev/null || echo 8)"

mkdir -p "$BUILD_ROOT" "$SRC_STAGE" "$WORK_DIR" "$OUT_EFI"

# mu_basecore release/202608 at the commit the published DarwinBoot.efi was built with
MU_BASECORE_COMMIT=20fa8d2f08786804a45a048d82aa705b1717fa3b
if [ ! -f "$EDK2_DIR/MdePkg/MdePkg.dec" ]; then
  echo "==> Cloning microsoft/mu_basecore (${MU_BASECORE_COMMIT:0:7}, shallow)..."
  git init -q "$EDK2_DIR"
  git -C "$EDK2_DIR" remote add origin https://github.com/microsoft/mu_basecore.git
  git -C "$EDK2_DIR" fetch -q --depth 1 origin "$MU_BASECORE_COMMIT"
  git -C "$EDK2_DIR" checkout -q --detach FETCH_HEAD
elif [ "$(git -C "$EDK2_DIR" rev-parse HEAD 2>/dev/null)" != "$MU_BASECORE_COMMIT" ]; then
  if [ "${1:-}" = --surface-m2 ] || [ "$M3" = 1 ]; then
    echo "Surface M2 requires mu_basecore $MU_BASECORE_COMMIT" >&2
    exit 1
  fi
  echo "WARNING: $EDK2_DIR is not at mu_basecore ${MU_BASECORE_COMMIT:0:7}; delete it to re-fetch the pinned commit" >&2
fi

# The DarwinBoot patches apply only on the pinned refs (scripts/fetch-refs.sh)
for pin in UniXNU_UniXNU:60f73051caf28c05c8833412d10a07d5dab2943e UniXNU_DarwinBoot:5243c68ec332a227fe3680cd5da6d5a0e127035c; do
  have="$(git -C "$ROOT_DIR/refs/${pin%%:*}" rev-parse HEAD 2>/dev/null || true)"
  [ "$have" = "${pin#*:}" ] || { echo "ERROR: refs/${pin%%:*} is at ${have:-nothing}, expected ${pin#*:}; run scripts/fetch-refs.sh" >&2; exit 1; }
done

if [ ! -f "$EDK2_DIR/MdePkg/Library/BaseFdtLib/libfdt/libfdt/fdt.c" ] || \
   [ ! -d "$EDK2_DIR/MdePkg/Library/MipiSysTLib/mipisyst/library/include" ] || \
   [ ! -d "$EDK2_DIR/BaseTools/Source/C/BrotliCompress/brotli/c" ]; then
  echo "==> Initializing required mu_basecore submodules..."
  git -C "$EDK2_DIR" submodule update --init --depth 1 \
    MdePkg/Library/BaseFdtLib/libfdt \
    MdePkg/Library/MipiSysTLib/mipisyst \
    BaseTools/Source/C/BrotliCompress/brotli
fi

if [ ! -x "$EDK2_DIR/BaseTools/Source/C/bin/GenFw" ]; then
  echo "==> Building EDK2 BaseTools C utilities..."
  make -C "$EDK2_DIR/BaseTools/Source/C" -j"$JOBS"
fi

# The loader's package keeps all headers in one folder, so an include names no folder there.
headers() {
  local f
  for f; do
    sed -E 's,(include ?\(?")[^"]*/([^"/]+"),\1\2,' "$ROOT_DIR/$f" > "$SRC_STAGE/DarwinBoot/DarwinBootPkg/Driver/${f##*/}"
  done
}

# Copy read-only refs into build staging so refs/ stays 100% untouched
rm -rf "$SRC_STAGE/package" "$SRC_STAGE/DarwinBoot"
cp -a "$ROOT_DIR/refs/UniXNU_UniXNU/package" "$SRC_STAGE/package"
cp -a "$ROOT_DIR/refs/UniXNU_DarwinBoot" "$SRC_STAGE/DarwinBoot"
for p in "$ROOT_DIR"/boot/patches/darwinboot-*.patch; do
  [ -f "$p" ] && patch -p1 -d "$SRC_STAGE/DarwinBoot" -i "$p"
done
if [ "${1:-}" = --surface-m2 ] || [ "$M3" = 1 ]; then
  patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-handoff/0001-single-cpu-handoff.patch"
  if [ "$ROOT_TEST" = 1 ]; then
    patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-handoff/0002-qemu-root-fixture.patch"
    if [ "$PID1_TEST" = 1 ]; then
      patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-handoff/0003-qemu-pid1.patch"
      if [ "$M3" = 1 ]; then
        patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-menu/0001-diagnostic-menu.patch"
        if [ "$M4" = 1 ]; then
          patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-smp/0001-profiles.patch"
          headers boot/SurfaceRanges.h
          if [ -n "$M5" ]; then
            patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-storage/0001-m5-boot.patch"
            if [[ "$M5_DESKTOP" == 1 || "$M5" == virt-apfs || "$M5" == virt-data || "$M5" == virt-aes-probe || "$M5" == virt-aes-compat ]]; then
              patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-storage/0002-virt-apfs.patch"
            fi
            if [[ "$M5" == storage-urs1-sam ]]; then
              patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-sam/0001-sam-evidence.patch"
              headers platform/acpi/{SamAcpi,TabletAcpi}.h boot/SamBoot.h drivers/wifi/{WifiBoot,WifiRange}.h drivers/storage/DiskBoot.h \
                platform/handoff/{WifiRam,WifiReserve,WifiHandoff,ProbeRecord,ProbePath,ProbeFile,ProbeEfi}.h
              if [[ -n "${SURFACE_M7_FIRMWARE:-}" ]]; then
                headers platform/acpi/AdrenoProbe.h drivers/gpu/GpuBoot.h platform/Version.h
              fi
            fi
            if [[ "$M5_DESKTOP" == 1 ]]; then
              # 27.3-0.1.6: the system may also be on the internal disk, and the menu finds what is on other volumes.
              patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-storage/0003-own-disk.patch"
              # 27.3-0.1.7: and the firmware can switch the machine off at the end.
              patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-storage/0004-power-off.patch"
              patch -F 0 -p1 -d "$SRC_STAGE/package" -i "$ROOT_DIR/boot/patches/unixnu-find-volume.patch"
              # 27.3-0.7.0: and a new version is tried once before it is the one that always starts.
              patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-storage/0005-trial.patch"
              # 27.3-0.8.1: nearly 13 GiB for macOS, or 12 if the firmware does not have them this time.
              patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-storage/0006-less-memory.patch"
              # 27.3-0.9.4: and the kernel is told how long all this took.
              patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-storage/0007-start-times.patch"
              # 27.3-1.0.1: and the emulator's kernel what else is free.
              patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-storage/0008-free-memory-written-down.patch"
              patch -F 0 -p1 -d "$SRC_STAGE/package" -i "$ROOT_DIR/boot/patches/unixnu-trial.patch"
              headers boot/OwnPartition.h boot/OwnStart.h boot/OffStart.h boot/StartClock.h platform/handoff/PowerOff.h
              cp "$ROOT_DIR/boot/OwnPartition.h" "$ROOT_DIR/boot/TrialStart.h" "$SRC_STAGE/package/UniXNUPkg/Library/UniXNULib/"
            fi
            cp "$M5_ROOT/$M5/SurfaceM5.h" "$SRC_STAGE/DarwinBoot/DarwinBootPkg/Driver/"
          else
            cp "$ROOT_DIR/build/surface-m4/SurfaceM4.h" "$SRC_STAGE/DarwinBoot/DarwinBootPkg/Driver/"
          fi
        fi
      elif [ -n "$HCR_SUFFIX" ]; then
        patch -F 0 -p1 -d "$SRC_STAGE/DarwinBoot" -i "$ROOT_DIR/boot/patches/surface-handoff/0004-qemu-hcr-replay.patch"
      fi
      if [ -z "$M5" ]; then cp "$HEADER" "$SRC_STAGE/DarwinBoot/DarwinBootPkg/Driver/"; fi
    fi
  fi
  headers boot/SurfaceWindow.h
fi

export WORKSPACE="$WORK_DIR"
export PACKAGES_PATH="$SRC_STAGE/package:$SRC_STAGE/DarwinBoot:$EDK2_DIR"
export EDK_TOOLS_PATH="$EDK2_DIR/BaseTools"
export CONF_PATH="$WORK_DIR/Conf"
export PYTHON_COMMAND="python3"
export CLANG_BIN="${CLANG_BIN:-/usr/bin/}"
export PATH="$EDK_TOOLS_PATH/BinWrappers/PosixLike:$EDK_TOOLS_PATH/Source/C/bin:$PATH"

mkdir -p "$CONF_PATH"
for f in target tools_def build_rule; do
  cp -f "$EDK_TOOLS_PATH/Conf/$f.template" "$CONF_PATH/$f.txt"
done

echo "==> Building UniXNUPkg (RELEASE, AARCH64, CLANGPDB)..."
build -p UniXNUPkg/UniXNUPkg.dsc -a AARCH64 -b RELEASE -t CLANGPDB -n "$JOBS"

echo "==> Building DarwinBootPkg (RELEASE, AARCH64, CLANGPDB)..."
build -p DarwinBootPkg/DarwinBoot.dsc -a AARCH64 -b RELEASE -t CLANGPDB -n "$JOBS"

cp -f "$WORK_DIR/Build/UniXNU/RELEASE_CLANGPDB/AARCH64/UniXNU.efi" "$OUT_EFI/UniXNU.efi"
cp -f "$WORK_DIR/Build/UniXNU/RELEASE_CLANGPDB/AARCH64/HelloPayload.efi" "$OUT_EFI/HelloPayload.efi"
cp -f "$WORK_DIR/build/DarwinBoot/RELEASE_CLANGPDB/AARCH64/DarwinBoot.efi" "$OUT_EFI/DarwinBoot.efi"

echo "==> Built EFI binaries in $OUT_EFI:"
ls -lh "$OUT_EFI"

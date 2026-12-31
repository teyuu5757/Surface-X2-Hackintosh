#!/usr/bin/env bash
# 在本仓库 build/xnu-x1e/ 下独立构建 X1E80100 裸机 XNU k27 内核（arm64e, MH_EXECUTE）
# 只读使用 ~/Documents/Github/xnulinux-dvm 的工具链、fakeroot、kdk 与 iig 预生成文件，绝不修改该仓库。
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SURFACE_KC=""
SURFACE_DESKTOP=0
if [[ "$#" == 1 && ( "$1" == --surface-m3 || "$1" == --surface-m4 || "$1" == --surface-m5 ) ]]; then
  SURFACE_KC="${1#--surface-}"
  if [[ "$SURFACE_KC" == m5 && "${X1E_KC_PROFILE:-legacy}" == 26C60 ]]; then
    SURFACE_DESKTOP=1
  fi
  set -- --surface-m2 --kc-test
fi
DVM="${DVM_DIR:-$HOME/Documents/Github/xnulinux-dvm}"
if [[ "${1:-}" == --surface-m2 ]]; then
  DVM="${DVM_DIR:-$ROOT/build/surface-m2/linux-dvm}"
fi
X="$DVM/out/x12377"
TC="$DVM/toolchains/linux"
FR="$X/fakeroot"
FH="$FR/usr/local/lib/kernel-arm64e"
SOURCE_CRYPTO=0
PROVIDER=""
PTHREAD_LIB=""
PROVIDER_OPTIONS=()
CHECK_OPTIONS=()

case "${1:-}" in
  "") source "$ROOT/kernel/x1e-profile.sh" ;;
  --surface-m2)
    X1E_SOURCE="$ROOT/build/surface-m2/kernel-el2"
    TEST_PROFILE=""
    unset XNU_NATIVE_TRUST_CACHE
    if [[ "${2:-}" != --kc-test ]]; then unset XNU_KC_SEGADDRS; fi
    if [[ "$#" == 6 ]]; then
      case "$6" in
        --root-test) TEST_PROFILE=root ;;
        --checkpoint-test) TEST_PROFILE=checkpoint ;;
        *) echo "Unknown Surface verification profile" >&2; exit 2 ;;
      esac
      X1E_SOURCE="$X1E_SOURCE-$TEST_PROFILE"
    fi
    WORK="$X1E_SOURCE"
    OUT_EFI="$ROOT/build/surface-m2"
    KERNEL_OUT="$OUT_EFI/kernel-surface.macho"
    if [[ "$#" == 2 && "$2" == --kc-test ]]; then
      # The fileset supplies corecrypto, pthread, Image4 and AMFI through
      # XNU's own kext startup. Never mix these with the standalone archives.
      X1E_SOURCE="$X1E_SOURCE-kc"
      KERNEL_OUT="$OUT_EFI/kernel-surface-kc.macho"
      if [[ -n "$SURFACE_KC" ]]; then
        X1E_SOURCE="$ROOT/build/surface-$SURFACE_KC/kernel-el2"
        KERNEL_OUT="$ROOT/build/surface-$SURFACE_KC/kernel-surface-$SURFACE_KC.macho"
        if [[ "$SURFACE_DESKTOP" == 1 ]]; then
          OUT_EFI="$ROOT/build/surface-m5/26C60"
          X1E_SOURCE="$OUT_EFI/kernel-el2"
          KERNEL_OUT="$OUT_EFI/kernel-surface-m5.macho"
        fi
      fi
      if [[ "$SURFACE_KC" == m3 ]]; then
        grep -q 'surface_m3_wait_pid = retval' "$X1E_SOURCE/xnu/bsd/kern/kern_exit.c"
      fi
      if [[ "$SURFACE_KC" == m4 || "$SURFACE_KC" == m5 ]]; then
        cmp "$ROOT/platform/smp/secondary.inc" "$X1E_SOURCE/xnu/osfmk/arm64/secondary.inc"
        cmp "$ROOT/platform/smp/surface_m4.inc" "$X1E_SOURCE/xnu/bsd/kern/surface_m4.inc"
        if [[ "$SURFACE_KC" == m5 ]]; then
          cmp "$ROOT/kernel/surface_m5.inc" "$X1E_SOURCE/xnu/bsd/kern/surface_m5.inc"
          patch --dry-run -s -R -f -F 0 -p1 -d "$X1E_SOURCE/xnu" \
            < "$ROOT/kernel/patches/surface-apfs/0003-kernel-data-update.patch"
        fi
      fi
      WORK="$X1E_SOURCE"
      cmp "$ROOT/kernel/root_test.inc" "$WORK/xnu/bsd/kern/root_test.inc"
      export XNU_NATIVE_TRUST_CACHE=1
      [[ -n "${XNU_KC_SEGADDRS:-}" && "${KERNEL_CONFIG:-DEVELOPMENT}" == DEVELOPMENT ]] || {
        echo "KC test requires DEVELOPMENT and the computed XNU_KC_SEGADDRS" >&2
        exit 2
      }
    elif [[ "${2:-}" == --verify-corecrypto && -n "${3:-}" ]] &&
       { [[ "$#" == 3 ]] || [[ ( "$#" == 5 || -n "$TEST_PROFILE" ) && "$4" == --with-pthread && -n "$5" ]]; }; then
      if [[ "${KERNEL_CONFIG:-DEVELOPMENT}" != DEVELOPMENT ]]; then
        echo "Provider verification requires the DEVELOPMENT profile" >&2
        exit 2
      fi
      SOURCE_CRYPTO=1
      PROVIDER="$WORK/verification/provider.a"
      KERNEL_OUT="$OUT_EFI/kernel-surface-crypto.macho"
      CHECK_OPTIONS=(--require-corecrypto)
      if [[ "$#" -ge 5 ]]; then
        PTHREAD_LIB="$WORK/verification/pthread.a"
        PROVIDER_OPTIONS=(--pthread "$5")
        CHECK_OPTIONS+=(--require-pthread)
        KERNEL_OUT="$OUT_EFI/kernel-surface-pthread.macho"
        if [[ "$TEST_PROFILE" == checkpoint ]]; then
          cmp "$ROOT/kernel/checkpoint.inc" "$WORK/xnu/bsd/kern/checkpoint.inc"
          KERNEL_OUT="$OUT_EFI/kernel-surface-checkpoint.macho"
          CHECK_OPTIONS+=(--require-checkpoint)
        elif [[ "$TEST_PROFILE" == root ]]; then
          cmp "$ROOT/kernel/root_test.inc" "$WORK/xnu/bsd/kern/root_test.inc"
          KERNEL_OUT="$OUT_EFI/kernel-surface-root.macho"
          CHECK_OPTIONS+=(--require-root)
        fi
      fi
    elif [ "$#" -ne 1 ]; then
      echo "usage: $0 --surface-m2 [--kc-test | --verify-corecrypto /path/to/apple-corecrypto [--with-pthread /path/to/libpthread [--root-test|--checkpoint-test]]]" >&2
      exit 2
    fi
    if [[ "$SURFACE_DESKTOP" == 1 ]]; then
      DARWIN_VERSION=27.3.0
      X1E_KC_PROFILE=26C60
    else
      DARWIN_VERSION=25.5.0
      X1E_KC_PROFILE=legacy
    fi
    export GUNYAH_LINUX_BIN="$TC/bin26"
    export PATH="/usr/lib/llvm-21/bin:$PATH"
    export SURFACE_LLVM_AR="$(command -v llvm-ar || true)"
    if [ ! -x "$SURFACE_LLVM_AR" ]; then
      echo "Missing llvm-ar for Surface platform archives" >&2
      exit 1
    fi
    if [ ! -f "$WORK/k27.tree" ] || ! grep -qx e023dd3da56fbd707c3fd179b029482ee0741be3 "$WORK/k27.tree"; then
      echo "Run kernel/prepare-kernel.sh first" >&2
      exit 1
    fi
    cmp "$ROOT/kernel/surface_el2_entry.inc" "$WORK/xnu/osfmk/arm64/surface_el2_entry.inc"
    if ! grep -q 'surface_m2_crypto_stage = 4' "$WORK/xnu/osfmk/vm/vm_map_store.c" ||
       ! grep -q 'if (!gController)' "$WORK/platform/ArmCpu/ArmCpu.cpp"; then
      echo "Preserve the old staging directory and run prepare-kernel.sh again." >&2
      exit 1
    fi
    missing=0
    for input in "$TC/bin26/target-clang" "$TC/bin26/target-clang++" "$X/gunyah-linux.mk" \
                 "$X/kdk" "$FR" "$FH/libfirehose_kernel.a" "$DVM/k27/iig/DEVELOPMENT_ARM64_BCM2837"; do
      if [ ! -e "$input" ]; then
        echo "Missing DroidVM build input $input" >&2
        missing=1
      fi
    done
    if [ "$missing" -ne 0 ]; then
      echo "Prepare a Surface toolchain with python3 kernel/prepare-linux.py" >&2
      exit 1
    fi
    ;;
  *) echo "usage: $0 [--surface-m2|--surface-m3|--surface-m4|--surface-m5]" >&2; exit 2 ;;
esac
T="$X1E_SOURCE/xnu"
# XNU is written for optimization at link time: current_thread(), cpu_number() or the switch for preemption live in files of their own and become one
# instruction only when the linker may merge them. Without it every one of them is a call. KERNEL_LTO=0 builds the old way (faster, for a quick look).
LTO="${KERNEL_LTO:-1}"
OBJ="$WORK/obj"
[[ "$LTO" == 1 ]] || OBJ="$WORK/obj-plain"
# How large a function may be to be merged into its callers in other files. Apple's 100 makes too much code: between the last extension of the collection and
# the kernel's end there is room for 9.2 MB. 50 makes 9.05 after the last step below, 25 8.86; the kernel without merging had 8.95.
KEEP_ALL="LDFLAGS_KERNEL_STRIP_LTO="
MERGE="LDFLAGS_KERNEL_LTO=-Wl,-mllvm,-inline-threshold=50"
[[ "$LTO" == 1 ]] || MERGE="LDFLAGS_KERNEL_LTO="
SYM="$WORK/sym"
DST="$WORK/dst"
PLAT="$X1E_SOURCE/platform"
KCONF="${KERNEL_CONFIG:-DEVELOPMENT}"
KCONF_LC="$(printf '%s' "$KCONF" | tr '[:upper:]' '[:lower:]')"
if [[ "$DARWIN_VERSION" == 27.3.0 ]]; then
  export KERNEL_BUILD_OBJROOT="xnu-12377.121.6-X1E-compat-26C60/${KCONF}_ARM64_BCM2837"
fi
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 12)}"

if grep -q '^xnu ' /proc/modules 2>/dev/null; then
  echo "ERROR: hosted xnu.ko is currently running; refusing heavy kernel build." >&2
  exit 1
fi

[ -d "$T/osfmk" ] || { echo "ERROR: clean XNU tree missing at $T" >&2; exit 1; }
[ -d "$PLAT/ArmCpu" ] && [ -d "$PLAT/ArmDTPlatform" ] || { echo "ERROR: platform driver sources missing at $PLAT" >&2; exit 1; }

mkdir -p "$OBJ/${KCONF}_ARM64_BCM2837" "$SYM" "$DST" "$OUT_EFI" "$WORK/tmp" "$WORK/cache"

export TMPDIR="$WORK/tmp"
export XDG_CACHE_HOME="$WORK/cache"
export PATH="$DVM/compat/droidvm-linux/shims:$TC/bin26:$TC/host-deps/usr/bin:/usr/bin:$PATH"
export PYTHONPATH="$DVM/compat/droidvm-linux/pyhook:$TC/python-deps"
export KERNEL_SDKROOT="$FR"
export GUNYAH_LINUX=1
export GUNYAH_LINUX_MAKEFILE="$X/gunyah-linux.mk"
export GUNYAH_LINUX_CC="$TC/bin26/target-clang"
export GUNYAH_LINUX_CXX="$TC/bin26/target-clang++"
export GUNYAH_LINUX_C_SUPPORT=0
export GUNYAH_APPLE_TARGET="arm64e-apple-ios26.0"
export CCC_OVERRIDE_OPTIONS="+-Wno-error=missing-designated-field-initializers +-Wno-unused-but-set-global"

# 拷贝预生成的 iig 输出，避免依赖 Xcode iig
( cd "$DVM/k27/iig" && find DEVELOPMENT_ARM64_BCM2837 -type f ) | while read -r f; do
  dst_f="${f/DEVELOPMENT_ARM64_BCM2837/${KCONF}_ARM64_BCM2837}"
  dst_f="${dst_f/\/DEVELOPMENT\//\/${KCONF}\/}"
  if [ ! -e "$OBJ/$dst_f" ]; then
    mkdir -p "$OBJ/$(dirname "$dst_f")"
    cp "$DVM/k27/iig/$f" "$OBJ/$dst_f"
  fi
  touch -c "$OBJ/$dst_f"
done

OBJDIR="$OBJ/${KCONF}_ARM64_BCM2837"
for o in osfmk/${KCONF}/start.o osfmk/${KCONF}/machine_routines.o pexpert/${KCONF}/pe_init.o osfmk/${KCONF}/startup.o \
  osfmk/${KCONF}/copyio.o osfmk/${KCONF}/pcb.o osfmk/${KCONF}/platform_tests.o iokit/${KCONF}/KernelConfigTables.cpo \
  osfmk/${KCONF}/prng_random.o pexpert/${KCONF}/pe_serial.o osfmk/${KCONF}/rtclock.o osfmk/${KCONF}/arm_init.o \
  osfmk/${KCONF}/link_compat.o bsd/${KCONF}/vfs_conf.o bsd/${KCONF}/mockfs_vfsops.o \
  mach.${KCONF_LC}.bcm2837.unstripped.noctf mach.${KCONF_LC}.bcm2837.unstripped mach.${KCONF_LC}.bcm2837 \
  mach.${KCONF_LC}.bcm2837.link/mach.${KCONF_LC}.bcm2837.linkarguments; do
  rm -f "$OBJDIR/$o"
done

# 若 MASTER 配置更新（如启用 mockfs / CONFIG_VOLFS），仅删生成的 Makefile 以触发 doconf 更新而不丢失其余 .o
if [ -e "$OBJDIR/bsd/${KCONF}/mockfs.h" ] && ! grep -q "define MOCKFS 1" "$OBJDIR/bsd/${KCONF}/mockfs.h" 2>/dev/null; then
  rm -f "$OBJDIR/bsd/${KCONF}/Makefile" "$OBJDIR/bsd/${KCONF}/bsd.filelist" "$OBJDIR/mach.${KCONF_LC}.bcm2837.link/mach.${KCONF_LC}.bcm2837.a"
fi
if [ -e "$OBJDIR/bsd/${KCONF}/Makefile" ] && ! grep -q -- "-DCONFIG_VOLFS" "$OBJDIR/bsd/${KCONF}/Makefile" 2>/dev/null; then
  rm -f "$OBJDIR/bsd/${KCONF}/Makefile" "$OBJDIR/bsd/${KCONF}/bsd.filelist" "$OBJDIR/bsd/${KCONF}/vfs_lookup.o" "$OBJDIR/mach.${KCONF_LC}.bcm2837.link/mach.${KCONF_LC}.bcm2837.a"
fi

ARM64E_FLAGS="-D__PTRAUTH_INTRINSICS__=1 -fptrauth-function-pointer-type-discrimination"
X_CFLAGS="$ARM64E_FLAGS -DXNU_SOURCE_CORECRYPTO14=$SOURCE_CRYPTO -DXNU_SOURCE_PTHREAD=0 -DXNU_NATIVE_PAN=1 -DXNU_ARM_DT_PLATFORM=1 -DXNU_ARMCPU=1 -DXNU_NATIVE_CS_HASH_CACHE=1 -Wno-reserved-identifier -Wno-pre-c11-compat -Wno-missing-designated-field-initializers -Wno-suggest-override -Wno-unnecessary-virtual-specifier -Wno-suggest-destructor-override -Wno-ms-bitfield-padding"
if [[ "$DARWIN_VERSION" == 27.3.0 ]]; then
  X_CFLAGS+=" -DX1E_ANE_COMPAT=1"
fi
if [[ "${X1E_KC_PROFILE:-legacy}" == 26C60 ]]; then
  X_CFLAGS+=" -DX1E_KC_26C60=1"
fi
LDX="-Wl,-no_fixup_chains -Wl,-threaded_starts_section"

run_kbuild() {
  local ld_archives="$1"
  local archive_deps="$2"
  make -C "$T" build SDKROOT=iphoneos ARCH_CONFIGS=ARM64 \
    MACHINE_CONFIGS=BCM2837 KERNEL_CONFIGS="$KCONF" KDKROOT="$X/kdk" \
    CFLAGS_EXTRA="$X_CFLAGS" \
    "start.o_SFLAGS_ADD=-DXNU_NATIVE_ARCH_TIMER=1" \
    "machine_routines.o_CFLAGS_ADD=-DXNU_VIRTUAL_TIMER_ONLY=1" \
    "pe_init.o_CFLAGS_ADD=-DXNU_DT_PANIC_REGION=1" \
    "startup.o_CFLAGS_ADD=-DXNU_NATIVE_TRUST_CACHE=${XNU_NATIVE_TRUST_CACHE:-0}" \
    "copyio.o_CFLAGS_ADD=-march=armv8.1-a" \
    "pcb.o_CFLAGS_ADD=-march=armv8.1-a" \
    "platform_tests.o_CFLAGS_ADD=-march=armv8.1-a" \
    LD_KERNEL_ARCHIVES="$ld_archives" \
    XNU_EXTERNAL_KERNEL_ARCHIVES="$archive_deps" \
    ARCH_STRING_FOR_CURRENT_MACHINE_CONFIG=arm64e LARGE_MEMORY_DEFINE=-UARM_LARGE_MEMORY \
    ARM64_LINK_ADDR=0xfffffff007004000 ARM64_PLKSEG_ADDR=0xfffffff004004000 \
    DEPLOYMENT_TARGET_FLAGS="-miphoneos-version-min=26.0 -DXNU_TARGET_OS_OSX" \
    DEPLOYMENT_LINKER_FLAGS="-Wl,-ios_version_min,26.0" \
    RC_DARWIN_KERNEL_VERSION="$DARWIN_VERSION" RC_ProjectSourceVersion=12377.121.6 \
    BUILD_LTO="$LTO" "$KEEP_ALL" "$MERGE" BOUND_CHECKS=0 BUILD_WERROR=0 MAKEJOBS="-j$JOBS" -k \
    OBJROOT="$OBJ" SYMROOT="$SYM" DSTROOT="$DST"
}

if [ ! -e "$OBJDIR/iokit/${KCONF}/IOPlatformExpert.cpo.json" ]; then
  echo "==> [Phase 1/3] Compiling XNU objects (first pass before platform libs)..."
  run_kbuild "$LDX -L$FH -lfirehose_kernel" "" > "$WORK/build-bootstrap-${KCONF_LC}.log" 2>&1 || true
fi

[ -e "$OBJDIR/iokit/${KCONF}/IOPlatformExpert.cpo.json" ] || {
  echo "ERROR: IOPlatformExpert.cpo.json was not generated; inspect $WORK/build-bootstrap-${KCONF_LC}.log" >&2
  exit 1
}

echo "==> [Phase 2/3] Compiling ArmDTPlatform and ArmCpu static libraries..."
python3 - "$OBJDIR/iokit/${KCONF}/IOPlatformExpert.cpo.json" "$PLAT" "$WORK/platform" <<'PY'
import json
import os
import subprocess
import sys
from pathlib import Path

recipe_path = Path(sys.argv[1])
plat_dir = Path(sys.argv[2])
plat_out = Path(sys.argv[3])
record = json.JSONDecoder().raw_decode(recipe_path.read_text())[0]

def compile_cpp(name: str, src: Path, obj: Path):
    cmd, args, idx = [], record["arguments"], 0
    while idx < len(args):
        v = args[idx]
        if v == record["file"]:
            cmd.append(str(src))
        elif v == "-o":
            cmd += ["-o", str(obj)]
            idx += 1
        elif v in ("-MF", "-MJ", "-MT", "-MQ"):
            idx += 1
        elif v == "-Xclang" and args[idx + 1].startswith("-W"):
            idx += 1
        # Machine code, not for the merging: these come in at the last link, which keeps only what the lists of exports name.
        elif v not in ("-MD", "-MMD", "-MP", "-g") and not v.startswith(("-W", "-flto")):
            cmd.append(v)
        idx += 1
    cmd += [
        "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
        "-Wno-c99-designator", "-Wno-reorder-init-list",
        "-Wno-deprecated-enum-enum-conversion", "-Wno-unnecessary-virtual-specifier",
        "-Wno-missing-designated-field-initializers", "-Wno-unused-but-set-global",
        "-Wno-unknown-warning-option",
    ]
    res = subprocess.run(cmd, cwd=record["directory"], capture_output=True, text=True)
    if res.returncode != 0:
        sys.stderr.write(res.stdout + res.stderr)
        sys.exit(res.returncode)
    print(f"  compiled {name}: {obj}")

for name in ("ArmDTPlatform", "ArmCpu"):
    src = plat_dir / name / f"{name}.cpp"
    (plat_out / name).mkdir(parents=True, exist_ok=True)
    obj = plat_out / name / f"{name}.o"
    lib = plat_out / name / f"lib{name}.a"
    compile_cpp(name, src, obj)
    if lib.exists():
        lib.unlink()
    ar = os.environ.get("SURFACE_LLVM_AR", "/usr/bin/llvm-ar")
    subprocess.run([ar, "rcs", str(lib), str(obj)], check=True)
PY

DT_LIB="$WORK/platform/ArmDTPlatform/libArmDTPlatform.a"
CPU_LIB="$WORK/platform/ArmCpu/libArmCpu.a"
if [ -n "$PROVIDER" ]; then
  python3 "$ROOT/kernel/build-provider.py" --source "$3" --dvm "$DVM" \
    --jobs "$JOBS" --output "$PROVIDER" "${PROVIDER_OPTIONS[@]}"
fi

echo "==> [Phase 3/3] Linking ${KERNEL_OUT:-$OUT_EFI/kernel-x1e.macho}..."
set +e
run_kbuild "$LDX -L$FH -lfirehose_kernel -Wl,-force_load,$DT_LIB -Wl,-force_load,$CPU_LIB${PROVIDER:+ $PROVIDER}${PTHREAD_LIB:+ -Wl,-force_load,$PTHREAD_LIB}" \
  "$DT_LIB $CPU_LIB${PROVIDER:+ $PROVIDER}${PTHREAD_LIB:+ $PTHREAD_LIB}" > "$WORK/build-${KCONF_LC}.log" 2>&1
rc=$?
set -e

grep -a -v "warning:" "$WORK/build-${KCONF_LC}.log" | grep -a -E "error:|Undefined|^  \"|duplicate" | cut -c1-200 | head -n 30 || true
if [ "$rc" != 0 ]; then
  echo "ERROR: kernel link failed ($rc). See $WORK/build-${KCONF_LC}.log" >&2
  exit "$rc"
fi

MACH_OUT="$OBJDIR/mach.${KCONF_LC}.bcm2837.unstripped.noctf"
grep -aqF "Darwin Kernel Version $DARWIN_VERSION:" "$MACH_OUT" || {
  echo "ERROR: unexpected Darwin release in $MACH_OUT" >&2
  exit 1
}
if [[ "$LTO" == 1 ]]; then
  # The link again (.LDFLAGS is the command of the first, as XNU's makefiles leave it), without what nobody uses: what the kernel's own code calls stays, and so do the names in XNU's lists of exports and in keep-symbols.exp.
  echo "==> Taking out what nobody uses..."
  link="$OBJDIR/mach.${KCONF_LC}.bcm2837.link/mach.${KCONF_LC}.bcm2837"
  llvm-nm -g --defined-only "$MACH_OUT" | awk '{print $3}' | LC_ALL=C sort -u > "$OBJDIR/have.names"
  { awk 'NF {print $NF}' "$OBJDIR/all-kpi.exp"; grep -v '^#' "$ROOT/kernel/keep-symbols.exp"; } | LC_ALL=C sort -u |
    LC_ALL=C comm -12 "$OBJDIR/have.names" - > "$OBJDIR/kept.exp"
  # shellcheck disable=SC2046
  ( cd "$OBJDIR" && $(tr -d '\0' < .LDFLAGS) -filelist nonltolink.filelist "$OBJDIR/justlto.o" -Wl,-exported_symbols_list,"$OBJDIR/kept.exp" \
      -Wl,-dead_strip,-no_dead_strip_inits_and_terms -o "$MACH_OUT.kept" $(cat "$link.linkarchives") ) > "$WORK/build-kept.log" 2>&1 || {
    grep -v "warning:" "$WORK/build-kept.log" | head -20 | cut -c1-200 >&2
    exit 1
  }
  MACH_OUT="$MACH_OUT.kept"
fi
KERNEL_OUT="${KERNEL_OUT:-$OUT_EFI/kernel-x1e.macho}"
mkdir -p "$(dirname "$KERNEL_OUT")"
if [[ "${1:-}" == --surface-m2 ]]; then
  python3 "$ROOT/kernel/verify_stage1.py" --board surface-pro-x2e --macho "$MACH_OUT"
fi
if [ -n "$PROVIDER" ]; then
  # Only the local test kernel acquires an integrity record. Preserve the baseline.
  publish="$(mktemp -d "$OUT_EFI/verify.XXXXXXXX")"
  trap 'rm -rf "$publish"' EXIT
  candidate="$publish/${KERNEL_OUT##*/}"
  cp "$MACH_OUT" "$candidate"
  python3 "$ROOT/kernel/build-provider.py" --finish --output "$candidate"
  python3 "$ROOT/kernel/verify_stage1.py" --board surface-pro-x2e --macho "$candidate" "${CHECK_OPTIONS[@]}"
  cp "$WORK/verification/License.txt" "$OUT_EFI/License-corecrypto.txt"
  mv "$candidate.crypto-hmac.json" "$KERNEL_OUT.crypto-hmac.json"
  mv "$candidate" "$KERNEL_OUT"
else
  cp -f "$MACH_OUT" "$KERNEL_OUT"
fi
ls -lh "$KERNEL_OUT"

#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The translation layer of the native GPU route (27.3-0.0.12): Metal's shaders and calls to Vulkan, as libxnu_m2v.dylib for arm64
# and arm64e. A component of its own under its own licence, like drivers/wifi's: this folder holds our bridge and our patches, and
# the library itself is fetched at a pinned revision and never committed.
#
#   steelbrain/metal2vulkan 2026-12-28.1273da0    GPL-2.0-or-later OR LGPL-3.0-or-later; ours to it: patches/
#   bridge/                                       GPL-2.0-or-later. The C functions of xnulinux's xnu-m2v-bridge (its header is
#                                                 unchanged) written again for the rewritten library, after UniXNU's AdrenoMetal
#   UniXNU/AdrenoMetal a28c12e                    MIT: bridge/RustPacBoundary.c, between Rust's arm64e code and the system's
#   refs/AFK-surf_xnulinux                        scripts/rust-pac-rewrite.py
#
# Why not the library of xnulinux's CPU plug-in, as until 27.3-0.0.11: it can read a picture that a pass draws into only with a
# feature Turnip lacks (fragmentShaderPixelInterlock), and copies the whole picture instead, in every frame. This one reads it in
# place through the attachment feedback loop.
#
#     drivers/gpu/translator/build.sh             everything under build/surface-m7/translator
# The Rust toolchain (nightly-2026-11-03, as the library names it) with rust-src lies there too:
#     RUSTUP_HOME=build/surface-m7/translator/rustup CARGO_HOME=build/surface-m7/translator/cargo \
#       rustup toolchain install nightly-2026-11-03 --profile minimal --component rust-src
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; REPO="$(cd "$HERE/../../.." && pwd)"
T="$REPO/build/surface-m7/translator"; SRC="$T/src"; OUT="$T/out"
LIBRARY=1273da017d3c735e3e6041a058029a5c9190a8bc
BOUNDARY=a28c12ee2abee7ad6297c43f54a2629a6c3c33d1
export RUSTUP_HOME="$T/rustup" CARGO_HOME="$T/cargo" CARGO_TARGET_DIR="$T/target" RUSTUP_TOOLCHAIN=nightly-2026-11-03-aarch64-apple-darwin
export PATH="$HOME/.cargo/bin:$PATH"
rustc --version | grep -q 1.101.0-nightly || { echo 'the toolchain is not there: see the head of this file'; exit 1; }

# at DIRECTORY URL REVISION [LOCAL CLONE]
at() {
  [[ -d $1/.git ]] || { mkdir -p "$1"; git -C "$1" init -q; }
  git -C "$1" config core.fsmonitor false
  git -C "$1" cat-file -e "$3^{commit}" 2>/dev/null || git -C "$1" fetch -q --depth 1 "${4:-$2}" "$3" 2>/dev/null || git -C "$1" fetch -q --depth 1 "$2" "$3"
  git -C "$1" checkout -q -f "$3"
  git -C "$1" clean -qfd
}
mkdir -p "$SRC" "$OUT"
at "$SRC/metal2vulkan" https://github.com/steelbrain/metal2vulkan.git $LIBRARY "$T/m2v"
at "$SRC/AdrenoMetal" https://github.com/UniXNU/AdrenoMetal.git $BOUNDARY "$T/AdrenoMetal"
for patch in "$HERE"/patches/*.patch; do git -C "$SRC/metal2vulkan" apply --whitespace=nowarn "$patch"; done
rsync -a --delete --exclude target "$HERE/bridge/" "$SRC/bridge/"

# No path of this machine in the output. The flags are kept apart by 0x1f, as folders have spaces in their names; of two prefixes that
# fit a path rustc takes the later one.
sep=$'\x1f'; flags=""
for map in "$HOME=/home" "$T=/translator" "$SRC=/src" "$CARGO_HOME=/cargo" "$RUSTUP_HOME=/rustup"; do flags+="${flags:+$sep}--remap-path-prefix=$map"; done
export CARGO_ENCODED_RUSTFLAGS="$flags"
declared() { sed 's|/\*.*\*/||' "$SRC/bridge/include/xnu_m2v.h" | grep -oE 'xm2v_[a-z0-9_]+\(' | tr -d '(' | sort -u; }
WORK="$CARGO_TARGET_DIR/link"; rm -rf "$WORK"; mkdir -p "$WORK/objects"
declared | sed 's/^/_/' > "$WORK/exports"

cargo build --locked --manifest-path "$SRC/bridge/Cargo.toml" --release --target aarch64-apple-darwin
clang -arch arm64 -mmacosx-version-min=26.0 -dynamiclib -Wl,-force_load,"$CARGO_TARGET_DIR/aarch64-apple-darwin/release/libxnu_m2v.a" -liconv -lSystem \
  -Wl,-dead_strip -Wl,-exported_symbols_list,"$WORK/exports" -install_name @rpath/libxnu_m2v.dylib -o "$WORK/arm64"

# arm64e, for the processes of the system, which sign their pointers. rustc's arm64e code neither signs function pointers nor checks
# them: the system's functions that take a function of Rust's go by way of RustPacBoundary.c, which signs it, and calls through a
# pointer by way of trampolines (rust-pac-rewrite.py). After xnulinux's scripts/build-m2v-arm64e.sh.
cargo build --locked --manifest-path "$SRC/bridge/Cargo.toml" --release --target arm64e-apple-darwin -Zbuild-std=std,panic_unwind
clang -arch arm64e -mmacosx-version-min=26.0 -O2 -I"$REPO/build/surface-m7/native-route/mesa/include" -c "$SRC/AdrenoMetal/bridge/RustPacBoundary.c" -o "$WORK/boundary.o"
(cd "$WORK/objects" && ar x "$CARGO_TARGET_DIR/arm64e-apple-darwin/release/libxnu_m2v.a")
objcopy="$(rustc --print sysroot)/lib/rustlib/aarch64-apple-darwin/bin/rust-objcopy"
for object in "$WORK/objects"/*.o; do
  "$objcopy" --redefine-sym _pthread_create=_nmb_pac_pthread_create --redefine-sym __tlv_atexit=_nmb_pac_tlv_atexit \
    --redefine-sym _atexit=_nmb_pac_atexit --redefine-sym ___cxa_atexit=_nmb_pac_cxa_atexit \
    --redefine-sym __dyld_register_func_for_add_image=_nmb_pac_dyld_register_func_for_add_image \
    --redefine-sym __Unwind_Backtrace=_nmb_pac_Unwind_Backtrace --redefine-sym _dlsym=_nmb_pac_dlsym "$object"
done
ar rcs "$WORK/pac.a" "$WORK/objects"/*.o
clang -arch arm64e -mmacosx-version-min=26.0 -dynamiclib -Wl,-force_load,"$WORK/pac.a" "$WORK/boundary.o" -liconv -lSystem \
  -Wl,-dead_strip -Wl,-exported_symbols_list,"$WORK/exports" -install_name @rpath/libxnu_m2v.dylib -o "$WORK/arm64e"
python3 "$REPO/refs/AFK-surf_xnulinux/gpu/xnu-cpu-metal/scripts/rust-pac-rewrite.py" "$WORK/arm64e"     # needs the local names

for arch in arm64 arm64e; do
  strip -x "$WORK/$arch" 2>/dev/null
  if LC_ALL=C grep -a -q -e /Users/ -e "$(id -un)" "$WORK/$arch"; then echo "a path of this machine is in the $arch half" >&2; exit 1; fi
  diff <(declared) <(nm -gU "$WORK/$arch" | sed -n 's/.* _\(xm2v_.*\)/\1/p' | sort -u) || { echo "the $arch half does not export what the header declares" >&2; exit 1; }
done
lipo -create "$WORK/arm64" "$WORK/arm64e" -output "$OUT/libxnu_m2v.dylib"
codesign -f -s - --timestamp=none "$OUT/libxnu_m2v.dylib" 2>/dev/null
codesign --verify --strict --all-architectures "$OUT/libxnu_m2v.dylib"
echo "PASS the translation layer: $OUT/libxnu_m2v.dylib ($(lipo -archs "$OUT/libxnu_m2v.dylib"), $(stat -f %z "$OUT/libxnu_m2v.dylib") bytes, $(declared | wc -l | tr -d ' ') functions)"

# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Sourced by the other scripts here, from the root of the repository, with the
# candidate's folder as $1 (build/surface-m7/<version>). It holds firmware/,
# and gets everything that is built. The loader and the kernel collection are
# compiled in the Linux container of kernel/prepare-linux.py; nothing here
# touches a disk. The numbers of milestones that are left are names of build
# folders and of boot arguments.
set -euo pipefail
umask 077
[[ -d ${1:-} && -f scripts/release/env.sh ]] || { echo "usage, from the repository's root: $0 build/surface-m7/<version>" >&2; exit 2; }
export X1E_KC_PROFILE=26C60
D=${1%/}
V=build/surface-m5/26C60/storage-urs1-sam
Q=build/surface-m2/toolchain/qemu-11.2/qemu/11.2.0
export SURFACE_M7_FIRMWARE="$D/firmware"
SOURCES=(boot kernel platform drivers userspace installer diagnostics
         third_party/snapdragon-hackintosh/stage1-kc/native-display    # the links to the always-on and the audio processor
         third_party/snapdragon-hackintosh/stage1-kc/native-audio
         third_party/snapdragon-hackintosh/stage1-kc/native-cdsp
         third_party/snapdragon-hackintosh/stage1-kc/native-video
         third_party/snapdragon-hackintosh/stage1-kc/native-usb4)
# Two worktrees must not build in one container, for each build replaces the sources there. A worktree with a container of its own has that
# one's name in build/container; it must not have "surface-k27" in it, by which the others find theirs.
container() {
  if [[ -e build/container ]]; then
    C=$(<build/container)
    [[ -n "$C" && "$(docker ps --filter "name=^$C\$" --format '{{.Names}}')" = "$C" ]] || { echo "the container $C of build/container is not running" >&2; return 1; }
    return
  fi
  C=$(docker ps --filter name=surface-k27 --format '{{.Names}}')
  [[ "$C" = surface-k27-2076-* ]]
}
# The container gets the sources as they are now, and keeps no file that is gone. Every script that compiles there calls this first: a start
# partition of 27.3-0.1.6 was built without it, from the sources of the build before, and went to the Surface like that.
sources() {
  git ls-files -z -co --exclude-standard "${SOURCES[@]}" "$@" | COPYFILE_DISABLE=1 tar --no-xattrs --null -T - -cf - |
    docker exec -i "$C" bash -c 'cd /project && rm -rf "$@" && tar --no-same-owner -xf -' -- "${SOURCES[@]}" "$@"
}
linux() {
  local i=0 args=() repo
  for repo in build/surface-m2/edk2-env/mu_basecore refs/UniXNU_DarwinBoot refs/UniXNU_UniXNU build/ath12k/src refs/lenzhang_UniXNU-xiaomipad8pro; do
    args+=(-e "GIT_CONFIG_KEY_$i=safe.directory" -e "GIT_CONFIG_VALUE_$i=/project/$repo"); i=$((i+1))
  done
  docker exec -e SURFACE_M7_FIRMWARE="$SURFACE_M7_FIRMWARE" -e GIT_CONFIG_COUNT=$i "${args[@]}" -w /project \
    -e X1E_KC_PROFILE=26C60 -e CLANG_BIN=/usr/lib/llvm-21/bin/ "$C" \
    bash -c 'export PATH=/usr/lib/llvm-21/bin:$PATH; exec "$@"' -- "$@"
}
desktop() { python3 -B installer/desktop.py build/surface-m5/macvm-workspace/mac.img --storage build/surface-m5/v35probe.json --urs1 --sam "$@"; }
unset SURFACE_M7_R8_ESP

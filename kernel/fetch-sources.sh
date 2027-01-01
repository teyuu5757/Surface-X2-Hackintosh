#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Minimal source set for the standalone EFI and the QEMU k27 assembly test.
# Existing checkouts are only inspected. No Linux SDK, KDK or IPSW downloads.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
mkdir -p refs build/surface-m2
fetch_source() {
  local dir="$1" repo="$2" pin="$3"
  if [ ! -e "$dir" ]; then
    git init -q "$dir"
    git -C "$dir" remote add origin "https://github.com/$repo.git"
    git -C "$dir" fetch --quiet --depth 1 origin "$pin"
    git -C "$dir" checkout --quiet --detach FETCH_HEAD
  fi
  if [ "$(git -C "$dir" rev-parse HEAD)" != "$pin" ]; then
    echo "Expected $repo at $pin. Existing $dir left intact." >&2
    exit 1
  fi
}
fetch_source refs/UniXNU_UniXNU UniXNU/UniXNU 60f73051caf28c05c8833412d10a07d5dab2943e
fetch_source refs/UniXNU_DarwinBoot UniXNU/DarwinBoot 5243c68ec332a227fe3680cd5da6d5a0e127035c
fetch_source refs/UniXNU_ArmCpu UniXNU/ArmCpu 1951cc8444b340d7d8879e9418220cf29eb711d7
fetch_source refs/UniXNU_ArmDTPlatform UniXNU/ArmDTPlatform 0d544705c2e89725caabc0542bb96bc8febd8c70
fetch_source refs/xnu-12377 apple-oss-distributions/xnu ac9718fb1af618d5ce8678d0dc6e8a58f252216f
DVM=refs/Droid-VM_macOS-DroidVM
fetch_source "$DVM" Droid-VM/macOS-DroidVM 68afa90f8a39b41d1dfbfc30572a0a3b71986007
K27=build/surface-m2/k27
EXPECTED=e023dd3da56fbd707c3fd179b029482ee0741be3
if [ ! -e "$K27" ]; then
  stage="$(mktemp -d "$K27.tmp.XXXXXXXX")"
  trap 'rm -rf "$stage"' EXIT
  git clone -q --no-checkout refs/xnu-12377 "$stage"
  git -C "$stage" checkout -q --detach ac9718fb1af618d5ce8678d0dc6e8a58f252216f
  # Follow the pinned lock order. Consume committed patches in a private copy.
  git -C "$DVM" archive HEAD patches/xnu-12377 | tar -xf - -C "$stage"
  python3 - "$stage" "$DVM" <<'PY'
import json
from pathlib import Path
import subprocess
import sys

tree, dvm = map(Path, sys.argv[1:])
lock = json.loads(subprocess.check_output(["git", "-C", dvm, "show", "HEAD:configs/env.lock.json"]))["x12377"]
series = [p for glob in lock["series"] for p in sorted((tree / lock["patches"]).glob(glob))]
subprocess.run(["git", "-C", tree, "-c", "user.name=Surface Build", "-c", "user.email=build@localhost",
                "am", "-q", "--committer-date-is-author-date", *(p.resolve() for p in series)], check=True)
PY
  rm -rf "$stage/patches/xnu-12377"
  [ "$(git -C "$stage" rev-parse 'HEAD^{tree}')" = "$EXPECTED" ]
  mv "$stage" "$K27"
fi
[ "$(git -C "$K27" rev-parse 'HEAD^{tree}')" = "$EXPECTED" ] || { echo "Unexpected k27 tree" >&2; exit 1; }
echo "Ready: $K27 at tree $EXPECTED"

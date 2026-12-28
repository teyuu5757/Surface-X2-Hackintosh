#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Boot the candidate's ESP in the emulator, up to the last step before the kernel.
source scripts/release/env.sh
python3 -B tests/platform/check_loader.py "$D/esp" "${2:?the kernel collection of the build before}" "$Q/../../qemu-test" "$Q/share/qemu/edk2-aarch64-code.fd" > "$D/loader.log" 2>&1 || { tail -18 "$D/loader.log"; exit 1; }
cat "$D/loader.log"

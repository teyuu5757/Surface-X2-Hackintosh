#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Boot the candidate's ESP in the emulator, up to the last step before the kernel.
source scripts/release/env.sh
python3 -B tests/platform/check_loader.py "$D/esp" "${2:?the kernel collection of the build before}" "$Q/../../qemu-test" "$Q/share/qemu/edk2-aarch64-code.fd" > "$D/loader.log" 2>&1 || { tail -18 "$D/loader.log"; exit 1; }
cat "$D/loader.log"
# The code for the internal disk, on an emulated one.
python3 -B tests/storage/run_nvme.py "$Q/../../qemu-test" | tail -1

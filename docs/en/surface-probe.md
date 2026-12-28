# Surface Pro 13-inch 12th Edition X2 Elite · M0 and M1

**Development rule** Before starting any feature, inspect [Guoguang’s upstream project](https://github.com/sqlsec/Snapdragon-Hackintosh). Check the target hardware revision, memory mappings and interface requirements against device logs where applicable. Distinguish measurements from assumptions. During initial bring-up, reuse compatible code directly and retain license notices. Record the revision, reused paths and any hardware differences that require changes.

These independent diagnostics inspect hardware. Neither boots macOS. Keep the Yoga setup, deployment, NVMe probing and logging scripts off the Surface. Connect only the USB boot medium for this test.

**[measured] Target baseline**  Windows output supplied by the owner shows SKU `Surface_Pro_13in_12th_Ed_Snapdragon_2076`, X2 Elite @ 4.03 GHz, 12 cores and 12 logical processors, UEFI `7.4560.155` and Adreno X2-85 driver `32.0.147.10`. The Samsung `MZ9L8512HFLU-00BMV-SAMSUNG` reports 512 B logical and 4096 B physical sectors. The owner reports 16 GB RAM, 512 GB storage and OLED. Firmware and driver versions may change with updates.

| Reference [upstream] | Target comparison and pending checks |
|---|---|
| [Microsoft's SKU list](https://learn.microsoft.com/en-us/surface/surface-system-sku-reference) shows both 11th and 12th Edition consumer models ending in 2076 | The complete SKU confirms the 12th Edition. The suffix alone is ambiguous |
| [Business specifications for the same generation](https://learn.microsoft.com/en-us/surface/tech-specs/surface-pro-13inch-12thedition-snapdragon) list 12-core X2 Elite, 16 GB and 512 GB options and a 2880 × 1920 OLED display | The reported configuration matches those options. Windows reported the sector sizes and M1 measured the GOP mode |

## M0 · Collect a Windows inventory

1. Extract `SurfaceProbe-M0-M1-arm64.zip` into an empty writable directory. Open Windows PowerShell 5.1 or PowerShell 7 there with standard permissions. Review the script and compare both hashes with `SHA256SUMS.txt` before running the last command. The manifest checks consistency only. It cannot authenticate the source.

```powershell
Get-FileHash .\Collect-Surface.ps1, .\EFI\BOOT\BOOTAA64.EFI -Algorithm SHA256
Get-Content .\SHA256SUMS.txt
.\Collect-Surface.ps1
```

2. Review the new `surface-m0-date-time.json` in the current directory. To choose a fresh filename use `.\Collect-Surface.ps1 -OutputPath .\surface-m0-run2.json`. The script refuses to overwrite files. If policy blocks it, stop and record the error. Leave the policy intact.
3. Check `target2076`, memory, graphics, NVMe, `secureBoot`, OS volume protection and `unavailable`. A `candidate` matches the full SKU, CPU model, 12 cores and GPU. Investigate `different` or `incomplete`. A match cannot verify the panel, boot compatibility or disk write safety. `null` means unknown. Protection `off` does not prove that the volume is unencrypted.
4. [upstream] [Confirm-SecureBootUEFI](https://learn.microsoft.com/powershell/module/secureboot/confirm-securebootuefi) requires administrator privileges. If the value is unknown, an authorized administrator can run `Confirm-SecureBootUEFI` separately and record the Boolean result. The full script need not run elevated.

The collector outputs selected fields including device model IDs, error codes and summaries of [ACPI tables visible to Windows](https://learn.microsoft.com/windows/win32/api/sysinfoapi/nf-sysinfoapi-getsystemfirmwaretable). It checks `APIC` and `FACP` checksums. Missing tables do not establish hardware absence. It uploads nothing and omits raw firmware, device instance paths, serial numbers, MAC addresses, volume IDs and recovery keys. **Review the JSON and photos for personal data before sharing.**

## M1 · One-time USB boot

**This EFI application is unsigned.** [upstream] [Surface UEFI Secure Boot policy](https://learn.microsoft.com/en-us/surface/manage-surface-uefi-settings) may block loading. Preparing media requires no change to Secure Boot. Secure Boot normally blocks this unsigned build. Changing this setting can trigger BitLocker recovery. Back up important data and confirm access to any applicable [BitLocker recovery key](https://support.microsoft.com/en-us/windows/security/encryption/find-your-bitlocker-recovery-key) from another device. Keep the key private. Preserve the Windows and Linux boot entries.

Proceed only if device policy permits the test, recovery is ready and M0 matches. Keeping Secure Boot enabled requires a build signed by a trusted signer. If the owner chooses to temporarily turn off Secure Boot, record the original configuration, make the change manually in Surface UEFI and restore it immediately after the test. Keep the TPM, keys and boot order intact. Stop if policy restricts access, the state is unclear or a signature error appears.

1. Copy the extracted `EFI` folder to the root of an **empty FAT32 USB stick**. Check for `\EFI\BOOT\BOOTAA64.EFI`. Leave recovery media, the internal EFI system partition and existing loaders untouched. Disconnect other USB devices.
2. [upstream] Follow [Microsoft's one-time USB boot instructions](https://support.microsoft.com/en-us/surface/drivers-firmware/boot-surface-from-a-usb-device). Shut down, insert the stick, hold volume down, press and release power, then release volume down when spinning dots appear under the logo.
3. Photograph all four pages. Each appears for about 15 seconds. After two automatic cycles the app returns to firmware at about 120 seconds. If a keyboard works, use `N` or space for next, `P` for previous and `Q` or `Esc` to return. Keys do not extend the total timeout.
4. At firmware, select the existing Windows Boot Manager, or power off, remove the stick and boot normally. If policy rejects the app, the screen stays blank, the device restarts repeatedly or recovery appears, stop and record the last visible symptom. Never photograph keys. Only perform the second cold boot after a normal return to Windows.

| Page | Photograph | Use [inference] |
|---|---|---|
| 1 | CurrentEL, boot MPIDR, CNTFRQ, granule fields, GOP mode, stride and framebuffer | Select EL1 / EL2 handoff. `first handle` might describe another display. `BltOnly` does not establish linear access |
| 2 | Map version, memory totals and six largest conventional regions with exclusive ends | Compare cold boots. Each is a separate descriptor. No allocation was attempted |
| 3 | ACPI root, rejected count, GICD, first GICR range if present, ITS count, MPIDR and GICR address for up to 16 enabled CPUs | Cross-check M0 APIC. Core count alone cannot identify clusters |
| 4 | FADT PSCI flags, GTDT interrupts, IORT / PPTT, DSDT pointer and up to eight MCFG segments | Check interrupts and bus information. Table presence cannot prove device usability |

Pages 3 and 4 share one ACPI snapshot. In v1.2, photograph the full line if `rejected` is nonzero. `first #` gives the one-based position of the first rejected root entry, followed by its signature and reason. `----` means the header was unsafe to read. `?` replaces unexpected characters. `null pointer` indicates a zero address. `header range` or `body range` means the header or entire table did not fit in one accepted descriptor. `length` falls outside 36 B to 1 MiB. `checksum`, `layout` and `duplicate` indicate a failed checksum, malformed structure or repeated APIC or MCFG table. The count alone cannot establish firmware damage.

[upstream] The app uses the [UEFI](https://uefi.org/specs/UEFI/2.11/04_EFI_System_Table.html) console and summarizes [ACPI](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) within accepted memory descriptors. Its map buffer holds 256 KiB. Oversize, malformed or missing data may appear unavailable. It never evaluates AML, scans device registers, writes disks or firmware variables, changes video mode or calls `ExitBootServices`.

## Acceptance and build

**[measured] First device run**  v1.1 displayed all four pages and the owner confirmed a normal return to Windows. The boot CPU reported EL2, affinity 0 and a 19.2 MHz counter. GOP reported 2880 × 1920, a stride of 2880 pixels and BGRX8. The largest single conventional descriptor covered 13 GiB. All 12 MPIDR / GICR pairs and eight MCFG segments matched M0. One of 18 XSDT entries was rejected. v1.1 did not record why.

**[measured] Second device run**  All four v1.2 photos agree with run one on EL2, boot CPU, counter, page granules, GOP, six largest conventional ranges, all 12 MPIDR / GICR pairs and eight MCFG segments. The descriptor count changed from 319 to 315. Windows SSH was available afterwards. Both ACPI pages report `first #2 RGRT length`. Windows read a 2,343,266-byte [Regulatory Graphics Resource Table](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) with checksum zero. This exceeds the probe’s 1 MiB limit. Keep that limit. [M2](surface-m2.md) does not consume RGRT.

**[measured] Optional read-only probe**  The default build remains v1.2. Run `python3 diagnostics/surface-probe/build.py --vhe` for v1.3 in `build/surface-probe/v1.3/`. Photograph all of page 1. It adds `ID_AA64MMFR1_EL1.VH` and the GIC interface field, and reads `HCR_EL2` only at EL2. QEMU verified output and exit at EL1 and at EL2 with and without VHE.

**[measured] Third device run**  All four pages from the v1.3 cold boot were checked. The boot CPU reported EL2, `ID_AA64MMFR1_EL1=0x1000110111312122`, `VH=1` and GIC interface field 3. `HCR_EL2=0x88000010` decodes to `E2H=0`, `TGE=1`, `VM=0`. The count of 315 memory descriptors, GOP, all 12 MPIDR / GICR pairs and eight ECAM ranges matched run two. RGRT still exceeded the probe limit. This read-only probe did not switch E2H.

Run from the repository root with Python 3.9+, Clang and `lld-link` (including the Rust toolchain copy, or set `CLANG` and `LLD_LINK`). Output goes to `build/surface-probe/` without `machine.env`. Tests also require PowerShell, Clang with ASan / UBSan and `qemu-system-aarch64`. Set `EDK2_CODE` to QEMU's `edk2-aarch64-code.fd`.

```sh
python3 diagnostics/surface-probe/build.py
pwsh -NoProfile -File tests/diagnostics/collector.ps1
T=diagnostics/surface-probe
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I"$T/efi" "$T/efi/facts.c" tests/diagnostics/facts.c -o build/surface-probe/test-facts
build/surface-probe/test-facts
python3 tests/diagnostics/probe_qemu.py "$EDK2_CODE"
python3 tests/diagnostics/probe_qemu.py "$EDK2_CODE" --el 2 --automatic
```

[measured] Host tests on a Mac used mocked Windows data and synthetic firmware tables. In QEMU 11.2, both EL1 without GOP and EL2 with GOP allowed navigation and return to the firmware menu. The EL2 no-input test completed two cycles and returned. These tests attach no physical disks.

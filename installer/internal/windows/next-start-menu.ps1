# SPDX-License-Identifier: BSD-2-Clause-Patent
# 27.3-0.1.6. The next start goes to the menu with macOS and Windows, without the external disk. The menu does this by itself at every start
# (boot/OwnStart.h); this is for the case that it was left out once. It uses the entry that the firmware has for the menu, once
# (bootsequence is BootNext); the order in which the firmware starts by itself (displayorder is BootOrder) stays as it is.
$ErrorActionPreference = 'Stop'
$Entries = (bcdedit /enum firmware | Out-String) -split '(\r?\n){2,}' | Where-Object { $_ -match 'Surface X2 Hackintosh' }
$Id = [regex]::Match(($Entries | Out-String), '\{[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}\}').Value
if (-not $Id) {
    Write-Host 'The firmware has no entry for the menu. Start it once from the external disk.' -ForegroundColor Red
    Read-Host 'Enter'; exit 1
}
bcdedit /set '{fwbootmgr}' bootsequence $Id
if ($LASTEXITCODE) { Read-Host 'It did not work. Enter'; exit 1 }
if ((Read-Host 'The next start goes to the menu. Restart now? (y/n)') -eq 'y') { shutdown /r /t 0 }

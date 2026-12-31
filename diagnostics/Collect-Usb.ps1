#requires -Version 5.1
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Windows, read-only. Keep the IORT, PnP paths and disk IDs on the machine.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\surface-probe\Collect-Surface.ps1"
if ((Get-CimInstance Win32_ComputerSystem).SystemSKUNumber -ne 'Surface_Pro_13in_12th_Ed_Snapdragon_2076') {
    throw 'Unexpected model'
}
function Get-PropertyValue($Id, $Key) {
    (Get-PnpDeviceProperty -InstanceId $Id -KeyName "DEVPKEY_Device_$Key" -ErrorAction SilentlyContinue).Data
}
function Get-Controller($Id) {
    for ($j=0; $Id -and $j -lt 20; $j++) {
        if ($Id -match '^ACPI\\(QCOM[0-9A-F]{4})\\') { return $Matches[1] }
        $Id = Get-PropertyValue $Id Parent
    }
}
$bytes = Read-AcpiTable IORT
function U32([int]$Offset) { [BitConverter]::ToUInt32($bytes, $Offset) }
if ($bytes.Length -lt 48 -or (U32 4) -ne $bytes.Length -or [Text.Encoding]::ASCII.GetString($bytes,0,4) -cne 'IORT') {
    throw 'Invalid IORT header'
}
$sum = 0
foreach ($b in $bytes) { $sum = ($sum + $b) -band 255 }
if ($sum) { throw 'Invalid IORT checksum' }
$count = U32 36
$pos = U32 40
if ($pos -lt 48 -or $count -gt 4096) { throw 'Invalid node table' }
$nodes = @(
    for ($i=0; $i -lt $count; $i++) {
        if ($pos + 16 -gt $bytes.Length) { throw 'Truncated node' }
        $len = [BitConverter]::ToUInt16($bytes, ($pos+1))
        $kind = $bytes[$pos]
        if ($len -lt 16 -or $pos + $len -gt $bytes.Length) { throw 'Invalid node' }
        if ($kind -in 3,4 -and $len -ge 32) {
            $node=[ordered]@{type=$kind; offset=$pos; base='0x{0:X}' -f [BitConverter]::ToUInt64($bytes,($pos+16))}
            if ($kind -eq 3) {
                $node['length']='0x{0:X}' -f [BitConverter]::ToUInt64($bytes,($pos+24))
            }
            $node
        } elseif ($kind -eq 1 -and $len -ge 31) {
            $n = U32 ($pos+8)
            $start = U32 ($pos+12)
            if ($n -and ($start -lt 30 -or $n -gt 4096 -or $start + $n * 20 -gt $len)) { throw 'Invalid mapping' }
            if ($n) {
                $name = [Text.Encoding]::ASCII.GetString($bytes,($pos+29),($start-29)).Split([char]0)[0]
                if ($name -match '^[\\._A-Z0-9]{1,64}$' -and $name -match 'USB|XHC|DWC|UHC|URS[0-9]') {
                    $ids = @(for ($k=0; $k -lt $n; $k++) {
                        $p = $pos + $start + $k * 20
                        [ordered]@{input=U32 $p; span=U32 ($p+4); output='0x{0:X}' -f (U32 ($p+8)); target=U32 ($p+12); flags=U32 ($p+16)}
                    })
                    [ordered]@{type=$kind; path=$name; coherent=((U32 ($pos+20)) -band 1); bits=$bytes[$pos+28]; ids=$ids}
                }
            }
        }
        $pos += $len
    }
)
$controllers = @(foreach ($d in (Get-CimInstance Win32_PnPEntity -Filter "PNPClass='USB' AND Present=TRUE")) {
    if ($d.DeviceID -notmatch '^ACPI\\(QCOM[0-9A-F]{4})\\') { continue }
    $model = $Matches[1]
    $resources = @(Get-CimAssociatedInstance -InputObject $d -Association Win32_PnPAllocatedResource -ResultClassName Win32_DeviceMemoryAddress -ErrorAction SilentlyContinue |
        ForEach-Object { [ordered]@{start='0x{0:X}' -f [uint64]$_.StartingAddress; end='0x{0:X}' -f [uint64]$_.EndingAddress} })
    $bios = Get-PropertyValue $d.DeviceID BiosDeviceName
    if ($bios -notmatch '^[\\._A-Z0-9]{1,64}$') { $bios=$null }
    [ordered]@{model=$model; acpi=$bios; errorCode=$d.ConfigManagerErrorCode; memory=$resources}
})
$external = @(foreach ($d in (Get-CimInstance Win32_DiskDrive)) {
    if ($d.Model -match 'Samsung.*T5') {
        [ordered]@{device='T5'; controller=Get-Controller $d.PNPDeviceID; sector=$d.BytesPerSector}
    }
})
[ordered]@{schema='surface-2076-usb/v1'; controllers=$controllers; iort=$nodes; external=$external} | ConvertTo-Json -Depth 8 -Compress

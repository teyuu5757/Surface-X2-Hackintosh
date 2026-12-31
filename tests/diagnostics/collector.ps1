# SPDX-License-Identifier: BSD-2-Clause-Patent
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../Collect-Surface.ps1"
function Assert-That($Condition, $Message) {
    if (-not $Condition) { throw $Message }
}
function Get-CimInstance {
    param([Parameter(Position=0)]$ClassName,$Property,$Namespace,$Filter)
    switch ($ClassName) {
        Win32_ComputerSystem { [pscustomobject]@{ Model='Surface Pro 13in 12th Ed Snapdragon'; SystemSKUNumber=$script:sku; Name='PRIVATE'; TotalPhysicalMemory=16000000000 } }
        Win32_PhysicalMemory { [pscustomobject]@{ Capacity=16GB; SerialNumber='PRIVATE' } }
        Win32_Processor { [pscustomobject]@{ Name='Snapdragon X2 Elite @ 4.03 GHz'; NumberOfCores=12; NumberOfLogicalProcessors=12 } }
        Win32_BIOS { [pscustomobject]@{ SMBIOSBIOSVersion='7.4560.155'; SerialNumber='PRIVATE' } }
        Win32_OperatingSystem { [pscustomobject]@{ BuildNumber='12345' } }
        Win32_VideoController { [pscustomobject]@{ Name='Qualcomm(R) Adreno(TM) X2-85 GPU'; DriverVersion='32.0.147.10'; PNPDeviceID='PRIVATE' } }
        Win32_PnPEntity {
            foreach ($id in 'HID\VID_04F3&PID_4504&COL01\PRIVATE','ACPI\MSHW0084\PRIVATE',
                     'PCI\VEN_144D&DEV_A80B&SUBSYS_12345678&REV_01\PRIVATE','BTHENUM\PRIVATE','MONITOR\ABC1234\PRIVATE') {
                [pscustomobject]@{ HardwareID=@($id); PNPClass='test'; Name='PRIVATE'; ConfigManagerErrorCode=0 }
            }
        }
        Win32_EncryptableVolume { throw 'PRIVATE: access denied' }
        default { throw 'Unexpected class' }
    }
}
function Get-Disk {
    [pscustomobject]@{ BusType='NVMe'; FriendlyName='MZ9L8512HFLU-00BMV-SAMSUNG'; LogicalSectorSize=512; PhysicalSectorSize=4096; SerialNumber='PRIVATE' }
    [pscustomobject]@{ BusType='USB'; FriendlyName='PRIVATE' }
}
function Confirm-SecureBootUEFI { return $false }
function Set-TestChecksum($Bytes) {
    $Bytes[9] = (0 - ($Bytes | Measure-Object -Sum).Sum) -band 255
}
function Read-AcpiTable($Name) {
    if ($Name -ne 'APIC') { return }
    $data = New-Object byte[] 204
    [Text.Encoding]::ASCII.GetBytes('APIC').CopyTo($data,0)
    $data[4]=204
    $data[44]=11; $data[45]=80; $data[56]=1; $data[113]=5; $data[114]=1
    $data[124]=11; $data[125]=80
    Set-TestChecksum $data
    return ,$data
}
$script:sku = 'Surface_Pro_13in_12th_Ed_Snapdragon_2076'
$r = Get-SurfaceInventory
Assert-That ($r.target2076 -eq 'candidate' -and $r.installedBytes -eq 16GB) 'wrong machine'
Assert-That ($r.nvme.Count -eq 1 -and $r.nvme[0].LogicalSectorSize -eq 512) 'storage'
Assert-That ($r.devices.Count -eq 4 -and $r.devices.modelId -contains 'HID\VID_04F3&PID_4504') 'PnP filter'
Assert-That ($r.acpi[0].enabledMpidrs.Count -eq 1 -and $r.acpi[0].enabledMpidrs[0] -eq '0x10500') 'MADT'
Assert-That ($r.secureBoot -eq $false -and ($r.unavailable -join ',') -eq 'osVolumeProtection') 'missing permissions vs false'
$path = Join-Path ([IO.Path]::GetTempPath()) ("test-m0-" + [IO.Path]::GetRandomFileName())
try {
    Write-SurfaceReport $r $path
    $json = [IO.File]::ReadAllText($path)
    Assert-That ($json -notmatch 'PRIVATE' -and ($json | ConvertFrom-Json).firmware -eq '7.4560.155') 'privacy'
    $blocked = $false
    try { Write-SurfaceReport $r $path } catch { $blocked = $true }
    Assert-That $blocked 'existing report overwritten'
} finally { [IO.File]::Delete($path) }
$script:sku = 'Surface_Pro_11th_Edition_2076'
function Confirm-SecureBootUEFI { throw 'access denied' }
function Read-AcpiTable($Name) {
    if ($Name -eq 'FACP') {
        $data = New-Object byte[] 132
        [Text.Encoding]::ASCII.GetBytes('FACP').CopyTo($data,0)
        $data[4]=132; $data[129]=3
        Set-TestChecksum $data
        return ,$data
    }
    if ($Name -ne 'APIC') { return }
    $data = New-Object byte[] 46
    [Text.Encoding]::ASCII.GetBytes('APIC').CopyTo($data,0)
    $data[4]=46
    Set-TestChecksum $data
    return ,$data
}
$r = Get-SurfaceInventory
Assert-That ($r.target2076 -eq 'different' -and $null -eq $r.secureBoot -and
             $r.unavailable -contains 'acpi.APIC' -and $r.unavailable -contains 'secureBoot' -and
             $r.acpi.Count -eq 1 -and $r.acpi[0].armBootFlags -eq 3) 'negative cases'
$bad = Read-AcpiTable FACP
$bad[129] = 1
$rejected = $false
try { ConvertFrom-AcpiTable FACP $bad } catch { $rejected = $true }
Assert-That $rejected 'checksum'
'PASS: mocked Windows inventory, partial results, privacy, malformed table, exclusive output'

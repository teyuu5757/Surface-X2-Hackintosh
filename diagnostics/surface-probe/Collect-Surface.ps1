#requires -Version 5.1
# SPDX-License-Identifier: BSD-2-Clause-Patent
# M0. Query only public hardware fields. Do not log exception text or instance paths.
[CmdletBinding()]
param([string] $OutputPath = (Join-Path (Get-Location) ("surface-m0-{0}.json" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))))

function Read-Section {
    param($Issues, [string] $Name, [scriptblock] $Query)
    $ErrorActionPreference = 'Stop'
    try {
        $result = & $Query
        if ($null -eq $result) { $Issues.Add($Name) }
        return $result
    } catch {
        $Issues.Add($Name)
        return $null
    }
}

# Whitelist a bounded *model* identifier. Never return a device instance suffix,
# computer name, user-chosen Bluetooth name, MAC, EDID, serial or volume ID.
function Get-ModelId([string] $Value) {
    if ($Value -match '^(PCI\\VEN_[0-9A-F]{4}&DEV_[0-9A-F]{4}(?:&SUBSYS_[0-9A-F]{8})?(?:&REV_[0-9A-F]{2})?|(?:USB|HID)\\VID_[0-9A-F]{4}&PID_[0-9A-F]{4}(?:&MI_[0-9A-F]{2})?|(?:ACPI|HID)\\(?:MSHW|QCOM|QCI|PNP|ELAN|VEN_QCOM&DEV_)[0-9A-F]{4}|MONITOR\\[A-Z]{3}[0-9A-F]{4})(?:[&\\]|$)') {
        return $Matches[1].ToUpperInvariant()
    }
}

function Get-DeviceSummary {
    $list = Get-CimInstance Win32_PnPEntity -Filter 'Present = TRUE' -Property HardwareID,PNPClass,ConfigManagerErrorCode
    $rows = foreach ($item in $list) {
        foreach ($raw in $item.HardwareID) {
            $model = Get-ModelId $raw
            if ($model) {
                [pscustomobject]@{
                    modelId = $model
                    class = [string]$item.PNPClass
                    errorCode = $item.ConfigManagerErrorCode
                }
                break
            }
        }
    }
    $rows | Sort-Object modelId,class,errorCode -Unique
}

function Read-AcpiTable([string] $Name) {
    # The Win32 API uses the big-endian provider 'ACPI' and little-endian table IDs.
    # Keep the raw buffer local to the parser. Only its summary goes in the report.
    if (-not ('SurfaceM0.Firmware' -as [type])) {
        Add-Type -Namespace SurfaceM0 -Name Firmware -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("kernel32.dll", ExactSpelling=true)]
public static extern uint GetSystemFirmwareTable(uint provider, uint id,
    [System.Runtime.InteropServices.Out] byte[] data, uint length);
'@
    }
    $id = [BitConverter]::ToUInt32([Text.Encoding]::ASCII.GetBytes($Name), 0)
    $n = [SurfaceM0.Firmware]::GetSystemFirmwareTable(0x41435049, $id, $null, 0)
    if ($n -eq 0) { return }
    if ($n -lt 36 -or $n -gt 4MB) { throw 'Invalid ACPI length' }
    $buf = New-Object byte[] $n
    if ([SurfaceM0.Firmware]::GetSystemFirmwareTable(0x41435049, $id, $buf, $n) -ne $n) {
        throw 'ACPI read failed'
    }
    return ,$buf
}

function Get-AcpiSummary($Issues) {
    foreach ($name in 'APIC','FACP','GTDT','MCFG','IORT','PPTT','SPCR','DSDT') {
        try {
            $buf = Read-AcpiTable $name
            if ($null -ne $buf) { ConvertFrom-AcpiTable $name $buf }
        } catch { $Issues.Add("acpi.$name") }
    }
}

function ConvertFrom-AcpiTable([string] $Name, [byte[]] $Bytes) {
    $n = $Bytes.Length
    if ($n -lt 36 -or [Text.Encoding]::ASCII.GetString($Bytes,0,4) -cne $Name -or
        [BitConverter]::ToUInt32($Bytes,4) -ne $n) { throw 'Bad header' }
    if ($Name -in 'APIC','FACP') {
        $sum = 0
        foreach ($b in $Bytes) { $sum = ($sum + $b) -band 255 }
        if ($sum) { throw 'Bad ACPI checksum' }
    }
    $info = [ordered]@{ signature = $Name; bytes = $n; revision = $Bytes[8] }
    if ($Name -eq 'APIC') {
        if ($n -lt 44) { throw 'Short MADT' }
        $info.enabledMpidrs = @(
            for ($p = 44; $p -lt $n; $p += $size) {
                if ($p + 2 -gt $n) { throw 'Truncated MADT' }
                $size = $Bytes[$p + 1]
                if ($size -lt 2 -or $p + $size -gt $n) { throw 'Bad MADT length' }
                if ($Bytes[$p] -eq 11 -and $size -lt 76) { throw 'Short GICC' }
                if ($Bytes[$p] -eq 11 -and ($Bytes[$p+12] -band 1)) {
                    '0x{0:X}' -f [BitConverter]::ToUInt64($Bytes, $p+68)
                }
            }
        )
    }
    if ($Name -eq 'FACP' -and $n -ge 131) {
        $info.armBootFlags = [BitConverter]::ToUInt16($Bytes,129)
    }
    [pscustomobject]$info
}

function Get-SurfaceInventory {
    $issues = New-Object 'System.Collections.Generic.List[string]'
    $machine = Read-Section $issues 'system' {
        $v = Get-CimInstance Win32_ComputerSystem -Property Model,SystemSKUNumber,TotalPhysicalMemory
        if ($v) {
            [ordered]@{ model = $v.Model; sku = $v.SystemSKUNumber; visibleBytes = $v.TotalPhysicalMemory }
        }
    }
    $ram = Read-Section $issues 'installedBytes' {
        (Get-CimInstance Win32_PhysicalMemory -Property Capacity | Measure-Object Capacity -Sum).Sum
    }
    $cpu = Read-Section $issues 'cpu' {
        $v = Get-CimInstance Win32_Processor -Property Name,NumberOfCores,NumberOfLogicalProcessors | Select-Object -First 1
        if ($v) {
            [ordered]@{ model = $v.Name; cores = $v.NumberOfCores; logical = $v.NumberOfLogicalProcessors }
        }
    }
    $gpu = @(Read-Section $issues 'video' {
        Get-CimInstance Win32_VideoController -Property Name,DriverVersion,CurrentHorizontalResolution,CurrentVerticalResolution |
            Select-Object Name,DriverVersion,CurrentHorizontalResolution,CurrentVerticalResolution
    } | Where-Object { $null -ne $_ })
    $disks = @(Read-Section $issues 'nvme' {
        Get-Disk | Where-Object { $_.BusType -eq 'NVMe' } |
            Select-Object FriendlyName,Size,LogicalSectorSize,PhysicalSectorSize,IsBoot,IsSystem
    } | Where-Object { $null -ne $_ })
    $fw = Read-Section $issues 'firmware' { (Get-CimInstance Win32_BIOS -Property SMBIOSBIOSVersion).SMBIOSBIOSVersion }
    $osBuild = Read-Section $issues 'osBuild' { (Get-CimInstance Win32_OperatingSystem -Property BuildNumber).BuildNumber }
    $secure = Read-Section $issues 'secureBoot' { Confirm-SecureBootUEFI }
    $protection = Read-Section $issues 'osVolumeProtection' {
        $v = Get-CimInstance -Namespace 'root\CIMV2\Security\MicrosoftVolumeEncryption' -ClassName Win32_EncryptableVolume -Property ProtectionStatus -Filter "DriveLetter='$env:SystemDrive'"
        if ($v) { switch ($v.ProtectionStatus) { 0 {'off'} 1 {'on'} default {'unknown'} } }
    }
    $devices = @(Read-Section $issues 'devices' { Get-DeviceSummary } | Where-Object { $null -ne $_ })
    $tables = @(Read-Section $issues 'acpi' { Get-AcpiSummary $issues } | Where-Object { $null -ne $_ })
    $match = 'incomplete'
    if ($machine.sku -and $cpu.model -and $cpu.cores -and $gpu.Count) {
        $match = 'different'
        if ($machine.sku -eq 'Surface_Pro_13in_12th_Ed_Snapdragon_2076' -and
            $cpu.model -match '\bX2 Elite\b' -and $cpu.cores -eq 12 -and
            ($gpu | Where-Object { $_.Name -match '\bX2-85\b' })) { $match = 'candidate' }
    }
    [ordered]@{
        schema = 'surface-m0/v1'
        target2076 = $match
        system = $machine
        installedBytes = $ram
        cpu = $cpu
        firmware = $fw
        osBuild = $osBuild
        secureBoot = $secure
        osVolumeProtection = $protection
        video = $gpu
        nvme = $disks
        devices = $devices
        acpi = $tables
        unavailable = $issues.ToArray()
    }
}

function Write-SurfaceReport($Report, [string] $Path) {
    $json = ConvertTo-Json -InputObject $Report -Depth 6
    $bytes = [Text.Encoding]::UTF8.GetBytes($json)
    $file = [IO.File]::Open($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path),
                            [IO.FileMode]::CreateNew, [IO.FileAccess]::Write)
    try { $file.Write($bytes, 0, $bytes.Length) } finally { $file.Dispose() }
}

if ($MyInvocation.InvocationName -ne '.') {
    $ErrorActionPreference = 'Stop'
    if ($env:OS -ne 'Windows_NT') { throw 'Run on the target Surface in Windows PowerShell.' }
    $report = Get-SurfaceInventory
    Write-SurfaceReport $report $OutputPath
    Write-Host "M0 saved: $OutputPath"
    Write-Host "2076 / X2 Elite / X2-85: $($report.target2076). This does not verify boot compatibility."
    if ($report.unavailable.Count) { Write-Warning ("Unavailable: " + ($report.unavailable -join ', ')) }
    if ($null -eq $report.secureBoot) {
        Write-Warning 'Secure Boot unknown. Stop at M0. An administrator can check Confirm-SecureBootUEFI separately.'
    } elseif ($report.secureBoot) {
        Write-Warning 'Secure Boot enabled. Stop at M0. The bundled EFI is unsigned. Leave protections intact.'
    } elseif ($report.target2076 -ne 'candidate') {
        Write-Warning 'Stop at M0 and review the hardware mismatch or missing fields.'
    } else {
        Write-Host 'Read the M1 policy, backup and recovery checks before any USB boot.'
    }
    Write-Host 'Review the JSON before sharing. Keep your BitLocker recovery key private.'
}

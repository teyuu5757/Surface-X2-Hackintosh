# SPDX-License-Identifier: BSD-2-Clause-Patent
# 27.3-0.1.6. Makes room for macOS on the internal disk, with Windows' own tools: C: becomes smaller by 152 GB, and behind it come three
# empty partitions of our own types. Nothing else is touched. It shows what it will do first and goes on only after JA/YES is typed.
# The sizes and types are those of installer/disk_layout.py (tests/storage/test_install.py compares them).
$ErrorActionPreference = 'Stop'
$Parts = @(
    @{ Name = 'start';  MiB = 1024;   Type = '{41898bf9-d498-4671-a279-81d49cc53388}' },
    @{ Name = 'iSC';    MiB = 500;    Type = '{69646961-6700-11aa-aa11-00306543ecac}' },
    @{ Name = 'system'; MiB = 153600; Type = '{7c3457ef-0000-11aa-aa11-00306543ecac}' })
$MiB = 1048576
$Need = ($Parts | ForEach-Object { $_.MiB } | Measure-Object -Sum).Sum + 16      # and a little for where they begin

function Stop-Here($Text) { Write-Host ''; Write-Host "STOP: $Text" -ForegroundColor Red; Write-Host 'Nothing more was changed.'; Read-Host 'Enter'; exit 1 }
function Show($Number) {
    Get-Partition -DiskNumber $Number | Sort-Object Offset |
        Format-Table PartitionNumber, DriveLetter, @{ n = 'GB'; e = { [math]::Round($_.Size / 1e9, 2) } }, Type, GptType | Out-String | Write-Host
}

$C = Get-Partition -DriveLetter C
$Disk = Get-Disk -Number $C.DiskNumber
if ($Disk.BusType -ne 'NVMe' -or $Disk.PartitionStyle -ne 'GPT') { Stop-Here 'Windows is not on an internal NVMe disk with a GPT.' }
Write-Host "Disk $($Disk.Number): $($Disk.FriendlyName), $([math]::Round($Disk.Size / 1e9)) GB"
Show $Disk.Number
$All = @(Get-Partition -DiskNumber $Disk.Number)
foreach ($P in $Parts) {
    if ($All | Where-Object { $_.GptType -eq $P.Type }) { Stop-Here "There is a partition of the type '$($P.Name)' already." }
}
$Locked = $null
try { $Locked = Get-BitLockerVolume -MountPoint C: } catch { Write-Host 'BitLocker cannot be asked on this Windows.' }
if ($Locked -and $Locked.VolumeStatus -ne 'FullyDecrypted') {
    Stop-Here "C: is encrypted ($($Locked.VolumeStatus)). Save the recovery key on another device and say so before going on."
}
$Room = Get-PartitionSupportedSize -DriveLetter C
$Size = $C.Size - $Need * $MiB
$Size = $Size - $Size % $MiB
if ($Size -lt $Room.SizeMin) { Stop-Here "Windows can make C: no smaller than $([math]::Round($Room.SizeMin / 1e9)) GB now, and it would have to be $([math]::Round($Size / 1e9)) GB." }
Write-Host "C: becomes smaller, from $([math]::Round($C.Size / 1e9, 1)) to $([math]::Round($Size / 1e9, 1)) GB. Behind it come three empty partitions:"
foreach ($P in $Parts) { Write-Host "  $($P.Name): $($P.MiB) MiB" }
$Answer = Read-Host 'Is there a backup of everything important, and shall this be done? Type YES'
if ($Answer -cne 'YES') { Stop-Here 'Not wanted.' }

Resize-Partition -DriveLetter C -Size $Size
$C = Get-Partition -DriveLetter C
$At = $C.Offset + $C.Size
$At = $At + ($MiB - $At % $MiB) % $MiB
foreach ($P in $Parts) {
    New-Partition -DiskNumber $Disk.Number -Offset $At -Size ($P.MiB * $MiB) -GptType $P.Type | Out-Null
    $At = $At + $P.MiB * $MiB
}
Show $Disk.Number
$Now = @(Get-Partition -DiskNumber $Disk.Number)
foreach ($P in $Parts) {
    $Made = @($Now | Where-Object { $_.GptType -eq $P.Type })
    if ($Made.Count -ne 1 -or $Made[0].Size -ne $P.MiB * $MiB) { Stop-Here "The partition '$($P.Name)' is not as it should be. Please send a picture of this window." }
}
Write-Host 'PASS: the three partitions are there.' -ForegroundColor Green
Read-Host 'Enter'

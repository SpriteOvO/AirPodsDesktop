# Keep the VIRTUAL radio (the one usbip-win2 presents) out of selective suspend.
# USB/IP carries no remote wakeup, so while BTHUSB has the virtual radio suspended nothing reads
# HCI events, and a connection the AirPods start would go unnoticed (design D3).
# This is the "Allow the computer to turn off this device to save power" setting, per devnode,
# through the WDM power-policy WMI class. Run in an elevated PowerShell while it is attached.
# Undo: run again with -Allow.
# -BackupDir (or APD_BLUETOOTH_BACKUP): this PC's backup folder, for the transcript.
# -Radio Intel|MediaTek picks the profile (DeviceDriver.psm1); by default the one known radio on
# this PC. -InstanceId picks the virtual devnode; by default the one present virtual radio.
param([string]$BackupDir, [string]$InstanceId, [string]$Radio, [switch]$Allow)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force
$backup = Resolve-BackupDir $BackupDir
$virtual = Resolve-UsbInstance $InstanceId (Get-RadioProfile $Radio).HardwareId -Virtual

Start-Transcript -Path (Join-Path $backup 'virtual-radio-power.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    $pattern = [regex]::Escape($virtual) + '_\d+$'
    $setting = Get-CimInstance -Namespace root\wmi -ClassName MSPower_DeviceEnable |
        Where-Object { $_.InstanceName -match $pattern }
    if (-not $setting) { throw "No power setting for $virtual; is the virtual radio attached?" }
    "Before: Enable=$($setting.Enable)"
    Set-CimInstance -InputObject $setting -Property @{ Enable = [bool]$Allow }
    $after = Get-CimInstance -Namespace root\wmi -ClassName MSPower_DeviceEnable |
        Where-Object { $_.InstanceName -match $pattern }
    "After:  Enable=$($after.Enable)"
    'DONE'
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

# I1 (Docs/Research/AapAccess.md 8.9) for any known radio: back up what the takeover changes,
# make a restore point and write RESCUE.txt, before Install-Takeover.ps1 runs.
# Run in an elevated PowerShell. It changes nothing on the radio; it writes files into the
# backup folder and creates one restore point.
#
# The folder holds registry exports and driver lists of this PC, including its Bluetooth address
# (the radio's Device Parameters): keep it outside the repository, never commit or share it.
#
# -BackupDir: the folder to create (for example ...\ApdBluetoothBackup\2026-12-01). Afterwards
# pass it to the other scripts, or set APD_BLUETOOTH_BACKUP to it.
# -Radio Intel|MediaTek picks the profile (DeviceDriver.psm1); by default the one known radio on
# this PC. -InstanceId picks the devnode; by default the one present physical radio.
param([Parameter(Mandatory)][string]$BackupDir, [string]$InstanceId, [string]$Radio)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force
$radioProfile = Get-RadioProfile $Radio
$instance = Resolve-UsbInstance $InstanceId $radioProfile.HardwareId
New-Item -ItemType Directory -Force $BackupDir | Out-Null
$backup = (Resolve-Path -LiteralPath $BackupDir).Path

Start-Transcript -Path (Join-Path $backup 'backup.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    $dev = Get-PnpDevice -InstanceId $instance -ErrorAction Stop
    $vendorInf = Get-DeviceDriverInf $instance
    $provider = (Get-PnpDeviceProperty -InstanceId $instance -KeyName DEVPKEY_Device_DriverProvider).Data
    "Radio: $($radioProfile.Name) $instance"
    "Driver: service=$($dev.Service) inf=$vendorInf provider=$provider"
    if ($provider -notmatch $radioProfile.Provider -or $dev.Service -ne 'BTHUSB') {
        throw "The radio is not on the $($radioProfile.Name) package under BTHUSB; back up before any takeover."
    }

    # ---- Lists (for comparison after a restore).
    pnputil /enum-drivers | Set-Content (Join-Path $backup 'drivers.txt')
    pnputil /enum-devices /class Bluetooth /drivers | Set-Content (Join-Path $backup 'bluetooth-devices.txt')
    pnputil /enum-devices /instanceid "$instance" /drivers /stack /properties | Set-Content (Join-Path $backup 'radio.txt')
    Get-PnpDevice -Class Bluetooth | Select-Object Status, Class, FriendlyName, InstanceId |
        Export-Csv (Join-Path $backup 'bluetooth-devices.csv') -NoTypeInformation -Encoding UTF8
    'Lists saved'

    # ---- The vendor package itself, so it can be added back even if the Driver Store loses it.
    $export = Join-Path $backup 'driver'
    New-Item -ItemType Directory -Force $export | Out-Null
    pnputil /export-driver $vendorInf $export
    if ($LASTEXITCODE -ne 0) { throw "pnputil /export-driver $vendorInf failed" }

    # ---- Registry (for comparison only; do not import these blindly).
    $driverKey = (Get-PnpDeviceProperty -InstanceId $instance -KeyName DEVPKEY_Device_Driver).Data
    $filters = @((Get-PnpDeviceProperty -InstanceId $instance -KeyName DEVPKEY_Device_LowerFilters).Data) | Where-Object { $_ }
    $keys = [ordered]@{
        'radio-enum.reg'   = "HKLM\SYSTEM\CurrentControlSet\Enum\$instance"
        'radio-driver.reg' = "HKLM\SYSTEM\CurrentControlSet\Control\Class\$driverKey"
        'svc-BTHUSB.reg'   = 'HKLM\SYSTEM\CurrentControlSet\Services\BTHUSB'
    }
    foreach ($f in $filters) { $keys["svc-$f.reg"] = "HKLM\SYSTEM\CurrentControlSet\Services\$f" }
    foreach ($k in $keys.GetEnumerator()) {
        reg export $k.Value (Join-Path $backup $k.Key) /y | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "reg export $($k.Value) failed" }
    }
    "Registry exported: $($keys.Keys -join ', ')"

    # ---- Restore point. Windows makes at most one every 24 h by default and then skips quietly,
    # so check that it exists.
    $description = "pre-ApdHciBridge $($radioProfile.Name)"
    Checkpoint-Computer -Description $description -RestorePointType MODIFY_SETTINGS
    $rp = Get-ComputerRestorePoint | Where-Object Description -eq $description | Select-Object -Last 1
    if ($rp) { "Restore point #$($rp.SequenceNumber) '$description'" }
    else { "WARNING: no restore point was made (System Protection off for C:, or one was made in the last 24 h)." }

    # ---- RESCUE.txt: what to do when Bluetooth is gone and the scripts cannot help.
    $vendorName = $dev.FriendlyName
    @"
Bluetooth rescue for this PC ($($radioProfile.Name) radio), written $(Get-Date -Format 'yyyy-MM-dd HH:mm').
Radio devnode: $instance
Vendor package: $vendorInf ($provider), exported to: $export
Restore point: $description

1. Scripted restore (elevated PowerShell, from Tools\ApdHciBridge\Driver\Takeover):
     .\Uninstall-BridgeTask.ps1 -BackupDir "$backup"
     .\Restore-VendorDriver.ps1 -BackupDir "$backup"
   then REBOOT: the vendor driver loads only after a restart, even when the script says DONE.

2. By hand, if the scripts fail:
     & 'C:\Program Files\USBip\usbip.exe' detach --all
     pnputil /enum-drivers        (find the "apdhcibridge*.inf" package, e.g. oemNN.inf)
     pnputil /delete-driver oemNN.inf /uninstall /force
     pnputil /scan-devices
   then reboot. Windows ranks $vendorInf first again.

3. Device Manager: Universal Serial Bus devices (or Bluetooth) > the radio > Update driver >
   Browse > Let me pick > "$vendorName". Reboot.

4. If $vendorInf is gone from the Driver Store:
     pnputil /add-driver "$export\*.inf" /subdirs /install
   then reboot.

5. Last resort: rstrui.exe, restore point "$description".
"@ | Set-Content (Join-Path $backup 'RESCUE.txt') -Encoding UTF8
    'RESCUE.txt written'
    "DONE. Use -BackupDir `"$backup`" with the other scripts, or: setx APD_BLUETOOTH_BACKUP `"$backup`""
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

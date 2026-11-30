# Undo Install-Takeover.ps1: put the Intel radio back on Intel's driver (oem117.inf), remove
# the takeover package and its certificate. Run in an elevated PowerShell.
# If this script cannot run at all, the manual path is in ApdBluetoothBackup\2026-11-30\RESCUE.txt.
$ErrorActionPreference = 'Stop'
$backup = 'C:\Users\User\Desktop\Project\ApdBluetoothBackup\2026-11-30'
$stateFile = Join-Path $backup 'intel-takeover.state.json'
$instance = 'USB\VID_8087&PID_0033\5&2AF8BBA2&0&14'
$intelInf = Join-Path $env:WINDIR 'INF\oem117.inf'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force

Start-Transcript -Path (Join-Path $backup 'intel-takeover-restore.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    $state = if (Test-Path $stateFile) { Get-Content $stateFile | ConvertFrom-Json } else { $null }
    if (-not $state) { 'No state file; restoring the driver only.' }

    # The bridge and the virtual radio go first, so nothing is using the physical one.
    if (Get-ScheduledTask -TaskName 'ApdHciBridge' -ErrorAction SilentlyContinue) {
        Stop-ScheduledTask -TaskName 'ApdHciBridge'
        Disable-ScheduledTask -TaskName 'ApdHciBridge' | Out-Null
        'Bridge task stopped and disabled (Uninstall-BridgeTask.ps1 removes it).'
    }
    Get-Process ApdHciBridge -ErrorAction SilentlyContinue | Stop-Process -Force
    & 'C:\Program Files\USBip\usbip.exe' attach --stop-all 2>$null
    & 'C:\Program Files\USBip\usbip.exe' detach --all 2>$null
    "Radio before: service=$((Get-PnpDevice -InstanceId $instance).Service) inf=$(Get-DeviceDriverInf $instance)"

    try {
        Install-DeviceDriver $instance $intelInf
    } catch {
        "Selecting oem117.inf failed ($($_.Exception.InnerException.Message)); falling back to removing the takeover package."
    }
    if ($state -and $state.oemInf) {
        # Also re-ranks the device if the explicit selection above failed; oem117 wins then.
        pnputil /delete-driver $state.oemInf /uninstall /force
        pnputil /scan-devices
    }
    if ($state -and $state.thumbprint) {
        certutil -delstore Root $state.thumbprint
        certutil -delstore TrustedPublisher $state.thumbprint
    }

    $dev = Get-PnpDevice -InstanceId $instance
    $inf = Get-DeviceDriverInf $instance
    "Radio now: $($dev.FriendlyName) service=$($dev.Service) inf=$inf status=$($dev.Status)"
    if ($dev.Service -eq 'BTHUSB' -and $inf -eq 'oem117.inf') {
        if (Test-Path $stateFile) { Remove-Item $stateFile }
        'DONE: Intel driver restored.'
    } else {
        'NOT RESTORED: see RESCUE.txt (Device Manager: pick "Intel(R) Wireless Bluetooth(R)").'
    }
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

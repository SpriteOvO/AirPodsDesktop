# Undo Install-Takeover.ps1: put the Intel radio back on Intel's driver package, remove the
# takeover package and its certificate. Run in an elevated PowerShell, then reboot: the Intel
# package asks for a restart, and until then the radio keeps running on WinUSB (8.22).
# If this script cannot run at all, the manual path is in RESCUE.txt in the backup folder.
#
# -BackupDir (or APD_BLUETOOTH_BACKUP): this PC's backup folder, which holds the state file.
# -InstanceId picks the physical radio; by default the one present physical 8087:0033 is used.
# -IntelInf names Intel's package (oemNN.inf). By default it comes from the state file; a state
# file from before it was recorded falls back to the one Intel Bluetooth package in the Driver
# Store that offers a driver for this radio.
param([string]$BackupDir, [string]$InstanceId, [string]$IntelInf)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force
$backup = Resolve-BackupDir $BackupDir
$stateFile = Join-Path $backup 'intel-takeover.state.json'
$instance = Resolve-UsbInstance $InstanceId 'USB\VID_8087&PID_0033'

# Intel's Bluetooth packages in the Driver Store that offer a driver for the radio.
function Find-IntelInf {
    @(Get-WindowsDriver -Online | Where-Object {
            $_.ClassName -eq 'Bluetooth' -and $_.ProviderName -match '^Intel' -and $_.Driver -match '^oem\d+\.inf$'
        } | Where-Object {
            try { Get-DeviceDriverCandidates $instance (Join-Path $env:WINDIR "INF\$($_.Driver)") | Out-Null; $true }
            catch { $false }
        } | ForEach-Object { $_.Driver } | Sort-Object -Unique)
}

Start-Transcript -Path (Join-Path $backup 'intel-takeover-restore.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    $state = if (Test-Path $stateFile) { Get-Content $stateFile | ConvertFrom-Json } else { $null }
    if (-not $state) { 'No state file; restoring the driver only.' }
    "Radio: $instance"

    if (-not $IntelInf -and $state -and $state.intelInf) { $IntelInf = $state.intelInf }
    if (-not $IntelInf) {
        $found = Find-IntelInf
        if ($found.Count -ne 1) {
            throw "Found $($found.Count) Intel Bluetooth package(s) for the radio ($($found -join ', ')). Pass -IntelInf oemNN.inf (see RESCUE.txt)."
        }
        $IntelInf = $found[0]
    }
    $intelInfPath = Join-Path $env:WINDIR "INF\$IntelInf"
    if (-not (Test-Path $intelInfPath)) { throw "$intelInfPath does not exist." }
    "Intel package: $IntelInf"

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
        Install-DeviceDriver $instance $intelInfPath
    } catch {
        "Selecting $IntelInf failed ($($_.Exception.InnerException.Message)); falling back to removing the takeover package."
    }
    if ($state -and $state.oemInf) {
        # Also re-ranks the device if the explicit selection above failed; Intel's package wins then.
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
    if ($dev.Service -eq 'BTHUSB' -and $inf -eq $IntelInf) {
        if (Test-Path $stateFile) { Remove-Item $stateFile }
        'DONE: Intel driver selected. Reboot to load it; Bluetooth stays off until then.'
    } else {
        'NOT RESTORED: see RESCUE.txt (Device Manager: pick "Intel(R) Wireless Bluetooth(R)").'
    }
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

# Undo Install-Takeover.ps1: put the radio back on its vendor's driver package, remove the
# takeover package and its certificate. Run in an elevated PowerShell, then reboot: vendor
# packages ask for a restart, and until then the radio keeps running on WinUSB (8.22).
# If this script cannot run at all, the manual path is in RESCUE.txt in the backup folder.
# (Before the radio profiles this script was Restore-IntelDriver.ps1.)
#
# -BackupDir (or APD_BLUETOOTH_BACKUP): this PC's backup folder, which holds the state file.
# -Radio Intel|MediaTek picks the profile (DeviceDriver.psm1); by default the one known radio on
# this PC. -InstanceId picks the devnode; by default the one present physical radio.
# -VendorInf (alias -IntelInf) names the vendor package (oemNN.inf). By default it comes from
# the state file; a state file without it falls back to the one package from the vendor in the
# Driver Store that offers a driver for this radio.
param([string]$BackupDir, [string]$InstanceId, [string]$Radio, [Alias('IntelInf')][string]$VendorInf)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force
$radioProfile = Get-RadioProfile $Radio
$backup = Resolve-BackupDir $BackupDir
$stateFile = Join-Path $backup $radioProfile.State
$instance = Resolve-UsbInstance $InstanceId $radioProfile.HardwareId

# The vendor's Bluetooth packages in the Driver Store that offer a driver for the radio.
function Find-VendorInf {
    @(Get-WindowsDriver -Online | Where-Object {
            $_.ClassName -eq 'Bluetooth' -and $_.ProviderName -match $radioProfile.Provider -and $_.Driver -match '^oem\d+\.inf$'
        } | Where-Object {
            try { Get-DeviceDriverCandidates $instance (Join-Path $env:WINDIR "INF\$($_.Driver)") | Out-Null; $true }
            catch { $false }
        } | ForEach-Object { $_.Driver } | Sort-Object -Unique)
}

Start-Transcript -Path (Join-Path $backup "takeover-restore-$($radioProfile.Name).log") -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    $state = if (Test-Path $stateFile) { Get-Content $stateFile | ConvertFrom-Json } else { $null }
    if (-not $state) { 'No state file; restoring the driver only.' }
    "Radio: $($radioProfile.Name) $instance"

    # intelInf: the field's name before the radio profiles.
    if (-not $VendorInf -and $state) { $VendorInf = if ($state.vendorInf) { $state.vendorInf } else { $state.intelInf } }
    if (-not $VendorInf) {
        $found = Find-VendorInf
        if ($found.Count -ne 1) {
            throw "Found $($found.Count) $($radioProfile.Name) Bluetooth package(s) for the radio ($($found -join ', ')). Pass -VendorInf oemNN.inf (see RESCUE.txt)."
        }
        $VendorInf = $found[0]
    }
    $vendorInfPath = Join-Path $env:WINDIR "INF\$VendorInf"
    if (-not (Test-Path $vendorInfPath)) { throw "$vendorInfPath does not exist." }
    "Vendor package: $VendorInf"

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
        Install-DeviceDriver $instance $vendorInfPath
    } catch {
        "Selecting $VendorInf failed ($($_.Exception.InnerException.Message)); falling back to removing the takeover package."
    }
    if ($state -and $state.oemInf) {
        # Also re-ranks the device if the explicit selection above failed; the vendor's package
        # wins then.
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
    if ($dev.Service -eq 'BTHUSB' -and $inf -eq $VendorInf) {
        if (Test-Path $stateFile) { Remove-Item $stateFile }
        'DONE: vendor driver selected. Reboot to load it; Bluetooth stays off until then.'
    } else {
        'NOT RESTORED: see RESCUE.txt (Device Manager: pick the vendor''s Bluetooth adapter driver).'
    }
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

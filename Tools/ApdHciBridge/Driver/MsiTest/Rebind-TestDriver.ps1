# Put the physical MSI Mystic Light controller back on WinUSB after it was switched away.
# Reuses the package Install-TestDriver.ps1 already signed and published; creates no certificate
# and touches no certificate store. Run in an elevated PowerShell.
# -BackupDir (or APD_BLUETOOTH_BACKUP): this PC's backup folder, for the state file and log.
# -HardwareId picks the controller; by default the one of 1462:7D99 and 1462:7D76 present.
# -InstanceId picks the device; by default the one present physical device with that ID.
param([string]$BackupDir, [string]$InstanceId, [string]$HardwareId)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force
$backup = Resolve-BackupDir $BackupDir
$stateFile = Join-Path $backup 'msi-test-driver.state.json'
$inf = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\Build\MsiTestPackage\ApdWinUsbTest.inf'))
$hwid = Resolve-KnownHardwareId $HardwareId @('USB\VID_1462&PID_7D99', 'USB\VID_1462&PID_7D76')
$instance = Resolve-UsbInstance $InstanceId $hwid

Start-Transcript -Path (Join-Path $backup 'msi-test-driver-rebind.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    if (-not (Test-Path $stateFile)) { throw 'The test package is not installed; run Install-TestDriver.ps1.' }
    if (-not (Test-Path $inf)) { throw "Signed package not found at $inf" }
    # The virtual copy must not be present, or the forced install would also land on it.
    $virtual = Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match ('^' + [regex]::Escape($hwid) + '\\') -and $_.InstanceId -ne $instance }
    if ($virtual) { throw "Detach the virtual device first: $($virtual.InstanceId -join ', ')" }

    "Before: $((Get-PnpDevice -InstanceId $instance).Service)"
    Add-Type -Namespace Apd -Name NewDev2 -MemberDefinition @'
[DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwnd, string hardwareId, string fullInfPath, uint installFlags, out bool rebootRequired);
'@
    $reboot = $false
    if (-not [Apd.NewDev2]::UpdateDriverForPlugAndPlayDevicesW([IntPtr]::Zero, $hwid, $inf, 1, [ref]$reboot)) {
        throw "UpdateDriverForPlugAndPlayDevices failed: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
    }
    "Reboot required: $reboot"
    "After: $((Get-PnpDevice -InstanceId $instance).Service)"
    'DONE'
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

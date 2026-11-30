# Undo Install-TestDriver.ps1. Run in an elevated PowerShell.
# Removes the package (the MSI device falls back to input.inf) and the test certificate.
# -BackupDir (or APD_BLUETOOTH_BACKUP): this PC's backup folder, which holds the state file.
# -InstanceId picks the device; by default the one present physical 1462:7D99 is used.
param([string]$BackupDir, [string]$InstanceId)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force
$backup = Resolve-BackupDir $BackupDir
$stateFile = Join-Path $backup 'msi-test-driver.state.json'
$instance = Resolve-UsbInstance $InstanceId 'USB\VID_1462&PID_7D99'

Start-Transcript -Path (Join-Path $backup 'msi-test-driver-uninstall.log') -Force | Out-Null
try {
    if (-not (Test-Path $stateFile)) { throw "No state file at $stateFile; nothing recorded to undo." }
    $state = Get-Content $stateFile | ConvertFrom-Json
    & 'C:\Program Files\USBip\usbip.exe' detach --all 2>$null

    if ($state.oemInf) {
        pnputil /delete-driver $state.oemInf /uninstall /force
        pnputil /scan-devices
    }
    if ($state.thumbprint) {
        certutil -delstore Root $state.thumbprint
        certutil -delstore TrustedPublisher $state.thumbprint
    }
    Remove-Item $stateFile
    $dev = Get-PnpDevice -InstanceId $instance
    "Device now: $($dev.FriendlyName) service=$($dev.Service) status=$($dev.Status)"
    'DONE'
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

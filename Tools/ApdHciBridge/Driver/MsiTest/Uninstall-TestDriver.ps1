# Undo Install-TestDriver.ps1. Run in an elevated PowerShell.
# Removes the package (the MSI device falls back to input.inf) and the test certificate.
$ErrorActionPreference = 'Stop'
$backup = 'C:\Users\User\Desktop\Project\ApdBluetoothBackup\2026-11-30'
$stateFile = Join-Path $backup 'msi-test-driver.state.json'
$instance = 'USB\VID_1462&PID_7D99\7D9924101807'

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

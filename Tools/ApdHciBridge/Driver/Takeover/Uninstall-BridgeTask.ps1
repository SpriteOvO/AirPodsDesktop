# Undo Install-BridgeTask.ps1: stop and remove the "ApdHciBridge" task and its copy of the bridge.
# Bluetooth is off afterwards until a bridge serves the radio again or Restore-VendorDriver.ps1 runs.
# The log (%ProgramFiles%\ApdHciBridge\logs) goes with the folder. Earlier installs logged to
# %ProgramData%\ApdHciBridge; that folder is left alone. Run in an elevated PowerShell.
# -BackupDir (or APD_BLUETOOTH_BACKUP): this PC's backup folder, for the transcript.
param([string]$BackupDir)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force
$backup = Resolve-BackupDir $BackupDir
$binDir = Join-Path $env:ProgramFiles 'ApdHciBridge'
$usbip = 'C:\Program Files\USBip\usbip.exe'
$taskName = 'ApdHciBridge'

Start-Transcript -Path (Join-Path $backup 'bridge-task-uninstall.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) {
        Stop-ScheduledTask -TaskName $taskName
        Unregister-ScheduledTask -TaskName $taskName -Confirm:$false
        'Task removed'
    }
    Get-Process ApdHciBridge -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -like "$binDir*" } | Stop-Process -Force
    if (Test-Path $binDir) { Remove-Item $binDir -Recurse -Force; "Removed $binDir" }

    # Stop the client's automatic re-attach attempts and drop the persistent entry.
    & $usbip attach --stop-all
    & $usbip detach --all
    & $usbip port --stash
    "Persistent (stashed) devices now (expected: none):"
    & $usbip list --stashed
    'DONE'
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

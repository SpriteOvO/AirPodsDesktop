# I6 (Docs/Research/AapAccess.md 8.5): run ApdHciBridge at startup as SYSTEM with --persist, and
# make usbip-win2 attach the virtual radio by itself every time its driver loads.
# Run in an elevated PowerShell, while the virtual radio is attached. Undo: Uninstall-BridgeTask.ps1.
#
# What it changes:
#   1. Copies ApdHciBridge.exe to %ProgramFiles%\ApdHciBridge (only administrators can write
#      there; the task runs it as SYSTEM).
#   2. Creates %ProgramData%\ApdHciBridge for the log, writable by SYSTEM and administrators only.
#   3. Registers the scheduled task "ApdHciBridge" (at startup, SYSTEM, restarted on failure)
#      and starts it. If another bridge still holds the radio, the task's bridge waits for it.
#   4. "usbip port --stash": the currently attached devices become persistent devices.
$ErrorActionPreference = 'Stop'
$backup = 'C:\Users\User\Desktop\Project\ApdBluetoothBackup\2026-11-30'
$instance = 'USB\VID_8087&PID_0033\5&2AF8BBA2&0&14'
# Release, so the RelWithDebInfo copy can keep running (and stay locked) during development.
$source = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\Build\Release\ApdHciBridge.exe'))
$binDir = Join-Path $env:ProgramFiles 'ApdHciBridge'
$logDir = Join-Path $env:ProgramData 'ApdHciBridge'
$usbip = 'C:\Program Files\USBip\usbip.exe'
$taskName = 'ApdHciBridge'

Start-Transcript -Path (Join-Path $backup 'bridge-task-install.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    if (-not (Test-Path $source)) { throw "Missing $source; build the bridge first." }
    if (-not (Test-Path $usbip)) { throw "Missing $usbip" }

    # Re-running replaces the installed bridge, so stop the running copy first.
    if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) {
        Stop-ScheduledTask -TaskName $taskName
    }
    Get-Process ApdHciBridge -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -like "$binDir*" } | Stop-Process -Force
    Start-Sleep 1

    New-Item -ItemType Directory -Force $binDir | Out-Null
    Copy-Item $source $binDir -Force
    $exe = Join-Path $binDir 'ApdHciBridge.exe'
    "Bridge copied to $exe"

    # SYSTEM appends to this log, so ordinary users must not be able to plant a link there.
    New-Item -ItemType Directory -Force $logDir | Out-Null
    icacls $logDir /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' | Out-Null
    $log = Join-Path $logDir 'bridge.log'
    "Log: $log"

    $arguments = "--instance `"$instance`" --persist --hci-trace --log `"$log`""
    $action = New-ScheduledTaskAction -Execute $exe -Argument $arguments
    $trigger = New-ScheduledTaskTrigger -AtStartup
    $principal = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
        -ExecutionTimeLimit ([TimeSpan]::Zero) -RestartCount 999 -RestartInterval (New-TimeSpan -Minutes 1) `
        -MultipleInstances IgnoreNew -StartWhenAvailable
    Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger -Principal $principal `
        -Settings $settings -Description 'AirPodsDesktop route C prototype: USB/IP bridge for the Intel radio' -Force | Out-Null
    Start-ScheduledTask -TaskName $taskName
    "Task registered and started: $((Get-ScheduledTask -TaskName $taskName).State)"

    # "port --stash" stashes what is imported right now, so wait until the radio is attached
    # (it may be in the middle of moving from another bridge to the task's).
    $deadline = (Get-Date).AddSeconds(90)
    while (-not ((& $usbip port) -match '8087:0033') -and (Get-Date) -lt $deadline) { Start-Sleep 2 }
    "Imported devices now:"
    & $usbip port
    if (-not ((& $usbip port) -match '8087:0033')) { throw 'The radio is not attached; nothing to stash. Run usbip attach -r 127.0.0.1 -b 1-1, then this script again.' }
    & $usbip port --stash
    "Persistent (stashed) devices:"
    & $usbip list --stashed
    'DONE'
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

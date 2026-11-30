# I6 (Docs/Research/AapAccess.md 8.5): run ApdHciBridge at startup as SYSTEM with --persist, and
# make usbip-win2 attach the virtual radio by itself every time its driver loads.
# Run in an elevated PowerShell, while the virtual radio is attached. Undo: Uninstall-BridgeTask.ps1.
#
# What it changes:
#   1. Copies ApdHciBridge.exe to %ProgramFiles%\ApdHciBridge (only administrators can write
#      there; the task runs it as SYSTEM).
#   2. Creates %ProgramFiles%\ApdHciBridge\logs for the log. Not %ProgramData%: any user can
#      create a folder there first and keep control of it as its owner, then redirect the
#      SYSTEM-written log with a link. Only administrators can create folders under Program
#      Files, and the script still refuses a link or a folder not owned by SYSTEM/administrators.
#   3. Registers the scheduled task "ApdHciBridge" (at startup, SYSTEM, restarted on failure)
#      and starts it. If another bridge still holds the radio, the task's bridge waits for it.
#   4. "usbip port --stash": the currently attached devices become persistent devices.
#   5. Puts Repair-Takeover.ps1, DeviceDriver.psm1 and takeover.json (the radio and the takeover
#      package from Install-Takeover.ps1's state file) next to the bridge, so the app can repair
#      the takeover elevated after another driver took the radio (8.24, 8.25).
#
# -InjectAap: the bridge also opens an AAP channel to the paired AirPods (AapInjector.h) and
# serves it to the app over a named pipe. -AapHoldSeconds 0 (default) keeps the channel open;
# a number closes it after that many seconds (the I8 test). The AirPods address is read from
# the paired device here, passed to the task only, and never printed. Run again without
# -InjectAap to turn injection off.
# -AapMask sets the four subscription bytes after opcode 0x0F (default FFFFFFFF; AirPods 5 sends no battery with FFFFFEFF).
# -KickAttach: when the bridge is ready, it asks usbip-win2 once to attach instead of waiting
# for the client's own retry (experimental; see 8.17).
# -PaceSco: hold SCO OUT back to the rate SCO IN arrives at, against the Data_Buffer_Overflow
# events during HFP (experimental; see 8.24).
# -BackupDir (or APD_BLUETOOTH_BACKUP) is the backup folder of this PC, for the transcript.
# -Radio Intel|MediaTek picks the profile (DeviceDriver.psm1); by default the one known radio on
# this PC. -InstanceId picks the devnode; by default the one present physical radio.
param([string]$BackupDir, [string]$InstanceId, [string]$Radio, [switch]$InjectAap, [int]$AapHoldSeconds = 0,
    [ValidatePattern('^[0-9A-Fa-f]{8}$')][string]$AapMask = 'FFFFFFFF', [switch]$KickAttach,
    [switch]$PaceSco)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force
$backup = Resolve-BackupDir $BackupDir
$radioProfile = Get-RadioProfile $Radio
$instance = Resolve-UsbInstance $InstanceId $radioProfile.HardwareId
# Release, so the RelWithDebInfo copy can keep running (and stay locked) during development.
$source = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\Build\Release\ApdHciBridge.exe'))
$binDir = Join-Path $env:ProgramFiles 'ApdHciBridge'
$logDir = Join-Path $binDir 'logs'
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

    # SYSTEM runs the exe and appends to the log: both folders must be real folders owned by
    # SYSTEM or administrators, never a link a user planted.
    $trustedOwners = @('S-1-5-18', 'S-1-5-32-544')
    foreach ($dir in $binDir, $logDir) {
        if (Test-Path $dir) {
            $item = Get-Item $dir -Force
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "$dir is a link; refusing to use it." }
            $owner = (Get-Acl $dir).GetOwner([Security.Principal.SecurityIdentifier]).Value
            if ($trustedOwners -notcontains $owner) { throw "$dir is owned by $owner, not SYSTEM or administrators; refusing to use it." }
        }
        else {
            New-Item -ItemType Directory $dir | Out-Null
        }
        icacls $dir /setowner '*S-1-5-32-544' | Out-Null
        icacls $dir /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' | Out-Null
    }
    $log = Join-Path $logDir 'bridge.log'
    if ((Test-Path $log) -and ((Get-Item $log -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "$log is a link; refusing to use it."
    }
    "Log: $log"

    Copy-Item $source $binDir -Force
    $exe = Join-Path $binDir 'ApdHciBridge.exe'
    "Bridge copied to $exe"

    # The app's one-click repair (8.25): it runs the script from here, elevated. Only
    # administrators can write this folder, so what runs elevated is what this script put here.
    Copy-Item (Join-Path $PSScriptRoot 'Repair-Takeover.ps1'), (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') $binDir -Force
    $takeoverState = Join-Path $backup $radioProfile.State
    $takeoverInf = if (Test-Path $takeoverState) { (Get-Content $takeoverState -Raw | ConvertFrom-Json).oemInf } else { $null }
    if ($takeoverInf) {
        @{ instance = $instance; takeoverInf = $takeoverInf } | ConvertTo-Json | Set-Content (Join-Path $binDir 'takeover.json')
        "Repair: $takeoverInf on the radio"
    }
    else {
        Remove-Item (Join-Path $binDir 'takeover.json') -ErrorAction SilentlyContinue
        "WARNING: no takeover package recorded in $takeoverState; the app's repair is unavailable."
    }

    $arguments = "--instance `"$instance`" --persist --hci-trace --log `"$log`""
    if ($InjectAap) {
        # BTHENUM\DEV_<12 hex digits> is the paired device node; its name says which one.
        # A device can leave a second, non-present node with the same address; count addresses.
        $hexes = @(Get-PnpDevice -Class Bluetooth | Where-Object {
                $_.FriendlyName -match 'AirPods' -and $_.InstanceId -match '^BTHENUM\\DEV_[0-9A-F]{12}\\' } |
            ForEach-Object { ([regex]::Match($_.InstanceId, '^BTHENUM\\DEV_([0-9A-F]{12})')).Groups[1].Value } |
            Sort-Object -Unique)
        if ($hexes.Count -ne 1) { throw "Expected one paired AirPods address, found $($hexes.Count)." }
        $hex = $hexes[0]
        $peer = (0..5 | ForEach-Object { $hex.Substring($_ * 2, 2) }) -join ':'
        $arguments += " --inject-aap $peer --aap-hold $AapHoldSeconds --aap-mask $AapMask"
        "AAP injection on for the paired AirPods (address not shown), hold $AapHoldSeconds s, mask $AapMask"
    }
    else {
        'AAP injection off'
    }
    if ($KickAttach) {
        $arguments += " --attach-with `"$usbip`""
        'Attach kick on'
    }
    if ($PaceSco) {
        $arguments += ' --pace-sco'
        'SCO pacing on'
    }
    $action = New-ScheduledTaskAction -Execute $exe -Argument $arguments
    $trigger = New-ScheduledTaskTrigger -AtStartup
    $principal = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
        -ExecutionTimeLimit ([TimeSpan]::Zero) -RestartCount 999 -RestartInterval (New-TimeSpan -Minutes 1) `
        -MultipleInstances IgnoreNew -StartWhenAvailable
    Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger -Principal $principal `
        -Settings $settings -Description "AirPodsDesktop route C prototype: USB/IP bridge for the $($radioProfile.Name) radio" -Force | Out-Null
    Start-ScheduledTask -TaskName $taskName
    "Task registered and started: $((Get-ScheduledTask -TaskName $taskName).State)"

    # "port --stash" stashes what is imported right now, so wait until the radio is attached
    # (it may be in the middle of moving from another bridge to the task's).
    $deadline = (Get-Date).AddSeconds(90)
    while (-not ((& $usbip port) -match $radioProfile.UsbIp) -and (Get-Date) -lt $deadline) { Start-Sleep 2 }
    "Imported devices now:"
    & $usbip port
    if (-not ((& $usbip port) -match $radioProfile.UsbIp)) { throw 'The radio is not attached; nothing to stash. Run usbip attach -r 127.0.0.1 -b 1-1, then this script again.' }
    & $usbip port --stash
    "Persistent (stashed) devices:"
    & $usbip list --stashed
    'DONE'
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

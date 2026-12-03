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
#   4. "usbip port --stash": the currently attached devices become persistent devices. Refused
#      unless the radio is attached on exactly one port.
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

$exportUrl = '127.0.0.1:3240/1-1' # the bridge's default --busid on loopback

# How many usbip ports hold the radio. One bridge serves one; a second is a leftover.
function Get-RadioPortCount {
    @((& $usbip port) -match [regex]::Escape($radioProfile.UsbIp)).Count
}

Start-Transcript -Path (Join-Path $backup 'bridge-task-install.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    if (-not (Test-Path $source)) { throw "Missing $source; build the bridge first." }
    if (-not (Test-Path $usbip)) { throw "Missing $usbip" }

    # Re-running replaces the installed bridge, so stop the running copy first, and wait until
    # Windows has let go of the virtual radio it served. Killed with the radio attached, that port
    # stayed for 25 s (2026-12-03, 8.32); the new bridge's attach then landed on a second port,
    # BTHUSB refused a second adapter (System event 6, code 31), and both ports were stashed.
    # Detach while the old bridge can still answer, so the session ends cleanly; usbip cannot
    # detach a port whose bridge is gone or busy, so never wait on it for long.
    # Only for an installed bridge: a first install takes the radio over from one run by hand.
    $installed = @(Get-Process ApdHciBridge -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$binDir*" })
    if ($installed.Count -gt 0 -and (Get-RadioPortCount) -gt 0) {
        $detach = Start-Process $usbip -ArgumentList 'detach', '--all' -NoNewWindow -PassThru
        if (-not $detach.WaitForExit(15000)) { 'usbip detach did not finish in 15 s; going on' }
    }
    if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) {
        Stop-ScheduledTask -TaskName $taskName
    }
    Get-Process ApdHciBridge -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -like "$binDir*" } | Stop-Process -Force
    if ($installed.Count -gt 0) {
        # With no bridge listening, usbip's own retries fail instead of adding a port.
        $deadline = (Get-Date).AddSeconds(60)
        while ((Get-RadioPortCount) -gt 0 -and (Get-Date) -lt $deadline) { Start-Sleep 2 }
        if ((Get-RadioPortCount) -gt 0) {
            & $usbip port
            throw 'The old virtual radio is still attached after 60 s. Restart Windows (the task starts the installed bridge at boot), then run this script again.'
        }
    }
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
        if ($dir -eq $logDir) {
            # The log records what the pipe gives only to the user at the console (in-ear state,
            # setting changes, call timing), so other accounts on the PC must not read it:
            # SYSTEM and administrators only. Files written under an earlier, wider grant are
            # brought back to the folder's ACL.
            icacls $dir /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' | Out-Null
            icacls $dir /remove:g '*S-1-5-32-545' | Out-Null
            if (Get-ChildItem $dir -Force | Select-Object -First 1) { icacls (Join-Path $dir '*') /reset /T /C /Q | Out-Null }
        }
        else {
            # Users read and run from here (the app checks for the repair script before offering it).
            icacls $dir /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' | Out-Null
        }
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
    # Never register over an existing task of this name. -Force replaces the definition but keeps
    # the task object, and with it whatever security descriptor its creator gave it: someone who
    # registered a task with this name first could keep the right to stop, disable or delete the
    # SYSTEM task. Deleting it first makes the new task a fresh object with the descriptor Windows
    # gives a task created by an administrator.
    $existing = Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue
    if ($existing) {
        "Replacing the existing task '$taskName' (author: $($existing.Author), runs as: $($existing.Principal.UserId))."
        Unregister-ScheduledTask -TaskName $taskName -Confirm:$false
        if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) {
            throw "The existing task '$taskName' could not be removed; not registering over it."
        }
    }
    Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger -Principal $principal `
        -Settings $settings -Description "AirPodsDesktop route C prototype: USB/IP bridge for the $($radioProfile.Name) radio" | Out-Null
    Start-ScheduledTask -TaskName $taskName
    "Task registered and started: $((Get-ScheduledTask -TaskName $taskName).State)"

    # "port --stash" stashes what is imported right now, so wait until the radio is attached
    # (it may be in the middle of moving from another bridge to the task's).
    $deadline = (Get-Date).AddSeconds(90)
    while ((Get-RadioPortCount) -eq 0 -and (Get-Date) -lt $deadline) { Start-Sleep 2 }
    "Imported devices now:"
    & $usbip port
    $ports = Get-RadioPortCount
    if ($ports -eq 0) { throw 'The radio is not attached; nothing to stash. Run usbip attach -r 127.0.0.1 -b 1-1, then this script again.' }
    # Stashing two ports would attach the radio twice at every boot.
    if ($ports -gt 1) { throw "The radio is attached on $ports ports; not stashing. Run usbip detach --all, restart the task, then this script again." }
    & $usbip port --stash
    "Persistent (stashed) devices:"
    $stashed = @(& $usbip list --stashed)
    $stashed
    $entries = @($stashed -match [regex]::Escape($exportUrl)).Count
    if ($entries -ne 1) { throw "The stash holds $entries entries for $exportUrl, not 1." }
    'DONE'
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

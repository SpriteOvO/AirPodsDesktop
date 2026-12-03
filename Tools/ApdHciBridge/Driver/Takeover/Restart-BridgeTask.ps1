# Bring Bluetooth back after the virtual radio stopped answering, without reinstalling anything.
# The sign: BTHUSB events 3 and 17 in the System log ("a command sent to the adapter has timed
# out", then the driver is unloaded), the virtual radio in error, and in bridge.log control
# transfers that end with "status -110 (win32 121)".
# Run in an elevated PowerShell. Bluetooth is off for the duration (about a minute).
#
# What is stuck then is the physical radio's control endpoint, not the bridge (2026-12-03: a new
# bridge process could not even read the device descriptor; restarting the radio's devnode fixed
# it at once). So by default this script restarts the physical radio and leaves the bridge alone:
#   1. "pnputil /restart-device" on the physical radio. The bridge (--persist) sees the removal,
#      ends the session, closes its handles and serves the radio again when it returns.
#   2. The usbip-win2 client lost its session without being detached, so it attaches again by
#      itself. If it has not after a while, it is asked once ("attach --once").
#   3. Wait until the virtual radio works.
#
# -RestartBridge also restarts the "ApdHciBridge" task first, in the order Install-BridgeTask.ps1
# uses when it replaces a running bridge (8.32): "usbip detach --all" while the old bridge can
# still answer, stop the task and the process, wait until Windows has let go of the old virtual
# radio (a bridge started before that gets its attach on a second port, and BTHUSB refuses a
# second adapter), start the task. After a detach the client does not return by itself until the
# next boot, which is why step 2 asks. On its own a bridge restart does not cure the fault above.
#
# The installed files, the task definition and the stashed usbip entry are left as they are.
# -BackupDir (or APD_BLUETOOTH_BACKUP): this PC's backup folder, for the transcript. Without
# either the script still runs, only without a transcript: it is meant for a PC that has no
# Bluetooth right now.
# -Radio Intel|MediaTek picks the profile (DeviceDriver.psm1); by default the one known radio on
# this PC. -InstanceId picks the devnode; by default the one present physical radio.
param([string]$BackupDir, [string]$InstanceId, [string]$Radio, [switch]$RestartBridge)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force
$radioProfile = Get-RadioProfile $Radio
$instance = Resolve-UsbInstance $InstanceId $radioProfile.HardwareId
$binDir = Join-Path $env:ProgramFiles 'ApdHciBridge'
$exe = Join-Path $binDir 'ApdHciBridge.exe'
$usbip = 'C:\Program Files\USBip\usbip.exe'
$taskName = 'ApdHciBridge'

# How many usbip ports hold the radio. One bridge serves one; a second is a leftover.
function Get-RadioPortCount {
    @((& $usbip port) -match [regex]::Escape($radioProfile.UsbIp)).Count
}

# The installed bridge's processes (not a copy run by hand from a build folder).
function Get-InstalledBridge {
    @(Get-Process ApdHciBridge -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$binDir*" })
}

# The virtual radio's devnode, as "status / problem", or a note when it is not there. While the
# physical radio does not answer, Windows shows the virtual copy as an unknown USB device with
# another hardware ID, which counts as not there.
function Get-VirtualRadioState {
    $prefix = '^' + [regex]::Escape($radioProfile.HardwareId) + '\\'
    $virtual = @(Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match $prefix } |
        Where-Object { -not (Test-PhysicalUsbDevice $_.InstanceId) })
    if ($virtual.Count -eq 0) { return 'not present' }
    ($virtual | ForEach-Object { "$($_.Status) / $($_.Problem)" }) -join '; '
}

$transcript = $false
try {
    $backup = Resolve-BackupDir $BackupDir
    Start-Transcript -Path (Join-Path $backup 'bridge-task-restart.log') -Force | Out-Null
    $transcript = $true
}
catch {
    "No transcript: $($_.Exception.Message)"
}

try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    if (-not (Test-Path $usbip)) { throw "Missing $usbip" }
    if (-not (Test-Path $exe)) { throw "Missing $exe; the bridge is not installed. Run Install-BridgeTask.ps1." }
    if (-not (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue)) {
        throw "There is no task '$taskName'. Run Install-BridgeTask.ps1."
    }

    "Radio: $instance"
    "Before: $(Get-RadioPortCount) usbip port(s) hold the radio; virtual radio: $(Get-VirtualRadioState); bridge running: $((Get-InstalledBridge).Count -gt 0)"

    $detached = $false
    if ($RestartBridge) {
        if ((Get-InstalledBridge).Count -gt 0 -and (Get-RadioPortCount) -gt 0) {
            # usbip cannot detach a port whose bridge is gone or busy, so never wait on it for long.
            $detach = Start-Process $usbip -ArgumentList 'detach', '--all' -NoNewWindow -PassThru
            if (-not $detach.WaitForExit(15000)) { 'usbip detach did not finish in 15 s; going on' }
            $detached = $true
        }
        Stop-ScheduledTask -TaskName $taskName
        Get-InstalledBridge | Stop-Process -Force
        'Bridge stopped'

        # With no bridge listening, usbip's own retries fail instead of adding a port.
        $deadline = (Get-Date).AddSeconds(60)
        while ((Get-RadioPortCount) -gt 0 -and (Get-Date) -lt $deadline) { Start-Sleep 2 }
        if ((Get-RadioPortCount) -gt 0) {
            & $usbip port
            throw 'The old virtual radio is still attached after 60 s. The bridge was NOT started again. Restart Windows (the task starts the installed bridge at boot).'
        }
        Start-Sleep 1
    }

    # The cure. The bridge holds the device open, but gives it up on the removal request; a
    # bridge that is not running holds nothing.
    $restart = pnputil /restart-device "$instance"
    $restart
    if ($LASTEXITCODE -eq 3010) {
        throw 'Windows wants a reboot to restart the radio. Restart Windows (the task starts the installed bridge at boot).'
    }
    if ($LASTEXITCODE -ne 0) { throw "pnputil /restart-device failed with exit code $LASTEXITCODE." }

    if ((Get-InstalledBridge).Count -eq 0) {
        Start-ScheduledTask -TaskName $taskName
        "Task started: $((Get-ScheduledTask -TaskName $taskName).State)"
    }

    # On 2026-12-03 the radio was back 46 s after the restart and the client attached 16 s
    # later by itself. After a detach it never does (the stashed entry is only attached when the
    # usbip-win2 driver loads), so ask then; --once, as the bridge's own kick does, so no second
    # set of automatic attempts is added next to the stashed one.
    $askAfter = (Get-Date).AddSeconds($(if ($detached) { 60 } else { 90 }))
    $deadline = (Get-Date).AddSeconds(180)
    $asked = $false
    while ((Get-VirtualRadioState) -notmatch '^OK /' -and (Get-Date) -lt $deadline) {
        if (-not $asked -and (Get-Date) -ge $askAfter -and (Get-RadioPortCount) -eq 0) {
            'Asking usbip to attach the radio'
            & $usbip attach -r 127.0.0.1 -b 1-1 --once
            $asked = $true
        }
        Start-Sleep 2
    }

    $ports = Get-RadioPortCount
    $state = Get-VirtualRadioState
    & $usbip port
    "After: $ports usbip port(s) hold the radio; virtual radio: $state"
    if ($ports -gt 1) {
        throw "The radio is attached on $ports ports. Run usbip detach --all, then this script again with -RestartBridge."
    }
    if ($state -match '^OK /') { 'DONE: the radio was restarted and the virtual radio is working.' }
    else { 'NOT WORKING: the virtual radio did not start within 3 minutes. Look at bridge.log (OP_REQ_IMPORT, "status -110") and the System event log (BTHUSB); restarting Windows power-cycles the radio.' }
}
catch {
    "FAILED: $($_.Exception.Message)"
}
finally {
    if ($transcript) { Stop-Transcript | Out-Null }
}

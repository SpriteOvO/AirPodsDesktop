# Restart the radio devnode so a newly selected driver actually loads.
# The Bluetooth Support Service (bthserv) holds the running BTHUSB stack open and vetoes the
# removal (Kernel-PnP event 225 on 2026-11-30), so stop it, restart the device, start it again.
# Run in an elevated PowerShell. Bluetooth drops for the duration.
# -BackupDir (or APD_BLUETOOTH_BACKUP): this PC's backup folder, for the transcript.
# -Radio Intel|MediaTek picks the profile (DeviceDriver.psm1); by default the one known radio on
# this PC. -InstanceId picks the devnode; by default the one present physical radio.
param([string]$BackupDir, [string]$InstanceId, [string]$Radio)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\DeviceDriver.psm1') -Force
$backup = Resolve-BackupDir $BackupDir
$instance = Resolve-UsbInstance $InstanceId (Get-RadioProfile $Radio).HardwareId

function Get-RunningStack {
    # Keep this file ASCII: Windows PowerShell 5.1 reads a BOM-less script in the ANSI code
    # page, so a literal CJK label would arrive garbled. Build the localized label instead.
    $stackLabel = "Stack|$([char]0x5806)$([char]0x758A)"
    $out = pnputil /enum-devices /instanceid "$instance" /stack
    $i = [Array]::FindIndex([string[]]$out, [Predicate[string]] { param($l) $l -match "^\s*($stackLabel)\s*:" })
    if ($i -lt 0) { return @() }
    $stack = @(($out[$i] -split ':', 2)[1].Trim())
    for ($j = $i + 1; $j -lt $out.Count -and $out[$j] -match '^\s{20,}\S'; $j++) { $stack += $out[$j].Trim() }
    $stack
}

Start-Transcript -Path (Join-Path $backup 'radio-restart.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    "Running stack before: $((Get-RunningStack) -join ' > ')"
    $wasRunning = (Get-Service bthserv).Status -eq 'Running'
    $dependents = @((Get-Service bthserv).DependentServices | Where-Object Status -eq 'Running')
    try {
        Stop-Service bthserv -Force   # also stops the services that depend on it
        'bthserv stopped'
        pnputil /restart-device "$instance"
    } finally {
        if ($wasRunning) {
            Start-Service bthserv
            $dependents | Start-Service -ErrorAction SilentlyContinue
            "bthserv started (and $($dependents.Count) dependent service(s))"
        }
    }
    $stack = Get-RunningStack
    "Running stack after: $($stack -join ' > ')"
    if ($stack -contains 'WINUSB' -or $stack -contains 'WinUSB') { 'DONE: WinUSB is loaded on the radio.' }
    else { 'NOT LOADED: WinUSB is still not the running driver; a reboot will load it.' }
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

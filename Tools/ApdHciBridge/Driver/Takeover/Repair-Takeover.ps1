# Put the takeover package (WinUSB) back on the radio after another driver took it, e.g. a
# vendor package from Windows Update (risk R15; decided in Docs/Research/AapAccess.md 8.24).
# The app runs this elevated (UAC) from %ProgramFiles%\ApdHciBridge, where Install-BridgeTask.ps1
# puts it next to DeviceDriver.psm1 and takeover.json; the bridge never runs it by itself.
# It creates no certificate and adds no package: it selects the one Install-Takeover.ps1 already
# signed and published.
#
# Exit codes: 0 repaired, 3 repaired but a reboot is needed before WinUSB loads, 2 nothing to
# repair (the radio is already on WinUSB), 1 failed.
$ErrorActionPreference = 'Stop'
$code = 1
$logDir = Join-Path $PSScriptRoot 'logs'
$log = if (Test-Path $logDir) { Join-Path $logDir 'repair.log' } else { Join-Path $env:TEMP 'ApdHciBridge-repair.log' }

Start-Transcript -Path $log -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    # Installed: the module sits next to this script. In the repository: one folder up.
    $module = @((Join-Path $PSScriptRoot 'DeviceDriver.psm1'), (Join-Path $PSScriptRoot '..\DeviceDriver.psm1')) |
        Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $module) { throw 'DeviceDriver.psm1 not found next to this script.' }
    Import-Module $module -Force

    $configPath = Join-Path $PSScriptRoot 'takeover.json'
    if (-not (Test-Path $configPath)) { throw "Missing $configPath; run Install-BridgeTask.ps1 again." }
    $config = Get-Content $configPath -Raw | ConvertFrom-Json
    if ($config.instance -notmatch '^USB\\') { throw "takeover.json names no USB device." }
    if ($config.takeoverInf -notmatch '^oem\d+\.inf$') { throw "takeover.json names no published package (oemNN.inf)." }
    $inf = Join-Path $env:WINDIR "INF\$($config.takeoverInf)"
    if (-not (Test-Path $inf)) { throw "$inf is gone; run Install-Takeover.ps1 again." }

    $dev = Get-PnpDevice -InstanceId $config.instance -ErrorAction Stop
    "Radio: $($config.instance)"
    "Radio before: service=$($dev.Service) inf=$(Get-DeviceDriverInf $config.instance) status=$($dev.Status)"
    if ($dev.Service -eq 'WINUSB') {
        'Nothing to repair: the radio is already on WinUSB.'
        $code = 2
    }
    else {
        # bthserv holds the running BTHUSB stack open and vetoes the stop (8.13), as in
        # Install-Takeover.ps1.
        $bthservWasRunning = (Get-Service bthserv).Status -eq 'Running'
        $dependents = @((Get-Service bthserv).DependentServices | Where-Object Status -eq 'Running')
        try {
            Stop-Service bthserv -Force
            $installed = Install-DeviceDriver $config.instance $inf
        } finally {
            if ($bthservWasRunning) {
                Start-Service bthserv
                $dependents | Start-Service -ErrorAction SilentlyContinue
            }
        }
        "Installed: $installed"
        $dev = Get-PnpDevice -InstanceId $config.instance
        "Radio after: service=$($dev.Service) inf=$(Get-DeviceDriverInf $config.instance) status=$($dev.Status)"
        if ($dev.Service -ne 'WINUSB') { throw 'The radio is not on WinUSB after the repair.' }
        if ($installed -match '\[reboot required\]') {
            'DONE: WinUSB is selected; it loads after a reboot.'
            $code = 3
        }
        else {
            'DONE: the radio is on WinUSB again; the bridge picks it up by itself.'
            $code = 0
        }
    }
} catch {
    "FAILED: $($_.Exception.Message)"
    if ($_.Exception.InnerException) { "  $($_.Exception.InnerException.Message)" }
    $code = 1
} finally {
    Stop-Transcript | Out-Null
}
exit $code

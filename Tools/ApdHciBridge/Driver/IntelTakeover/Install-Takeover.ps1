# I4: hand the built-in Intel Bluetooth radio to WinUSB (Docs/Research/AapAccess.md 8.5).
# Run in an elevated PowerShell. Undo with Restore-IntelDriver.ps1 in this folder.
#
# AFTER THIS SCRIPT THE PC HAS NO BLUETOOTH until ApdHciBridge serves the radio (I5) or the
# restore script runs. Keyboards and mice on this PC are USB, so input keeps working.
#
# What it changes:
#   1. Creates a self-signed code-signing certificate (code signing EKU only), signs one catalog
#      for ApdHciBridge.inf, then DELETES the private key. It is valid for 20 years: the catalog
#      carries no timestamp, and Repair-Takeover.ps1 selects the same package again whenever
#      another driver took the radio; with the key gone, a long validity signs nothing more.
#   2. Adds the public certificate to LocalMachine\Root and LocalMachine\TrustedPublisher.
#   3. Adds the package to the Driver Store WITHOUT letting Windows install it anywhere.
#   4. Installs it on exactly one devnode, the physical radio, with DiInstallDevice.
#
# -BackupDir (or APD_BLUETOOTH_BACKUP): this PC's backup folder with RESCUE.txt; the state file
# that Restore-IntelDriver.ps1 reads goes there, including which Intel INF the radio was on.
# -InstanceId picks the physical radio; by default the one present physical 8087:0033 is used.
param([string]$BackupDir, [string]$InstanceId)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
Import-Module (Join-Path $here '..\DeviceDriver.psm1') -Force
$stage = [IO.Path]::GetFullPath((Join-Path $here '..\..\Build\IntelTakeoverPackage'))
$backup = Resolve-BackupDir $BackupDir
$stateFile = Join-Path $backup 'intel-takeover.state.json'
$instance = Resolve-UsbInstance $InstanceId 'USB\VID_8087&PID_0033'
$makecat = Find-WindowsSdkTool 'makecat.exe'
$signtool = Find-WindowsSdkTool 'signtool.exe'

Start-Transcript -Path (Join-Path $backup 'intel-takeover-install.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    if (Test-Path $stateFile) { throw "Already taken over ($stateFile exists). Run Restore-IntelDriver.ps1 first." }

    # ---- Preflight: refuse unless the machine is in the state the plan assumes.
    $dev = Get-PnpDevice -InstanceId $instance -ErrorAction Stop
    $inf0 = Get-DeviceDriverInf $instance
    $provider0 = (Get-PnpDeviceProperty -InstanceId $instance -KeyName DEVPKEY_Device_DriverProvider).Data
    "Radio: $instance"
    "Radio before: $($dev.FriendlyName) service=$($dev.Service) inf=$inf0 provider=$provider0 status=$($dev.Status)"
    # Intel's own package (an oemNN.inf from Intel on BTHUSB) is what the restore goes back to.
    if ($inf0 -notmatch '^oem\d+\.inf$' -or $provider0 -notmatch '^Intel' -or $dev.Service -ne 'BTHUSB') {
        throw "Expected the radio on Intel's driver package (BTHUSB, an oemNN.inf from Intel), found inf='$inf0' provider='$provider0' service='$($dev.Service)'. Stopping."
    }
    if (-not (Test-Path 'C:\Program Files\USBip\usbip.exe')) { throw 'Missing C:\Program Files\USBip\usbip.exe' }
    $bridges = 'Release', 'RelWithDebInfo' | ForEach-Object { Join-Path $here "..\..\Build\$_\ApdHciBridge.exe" }
    if (-not ($bridges | Where-Object { Test-Path $_ })) { throw 'Missing ApdHciBridge.exe; build the bridge first.' }
    $btInput = Get-PnpDevice -Class Keyboard, Mouse -PresentOnly | Where-Object {
        $p = $_.InstanceId
        for ($i = 0; $i -lt 6 -and $p; $i++) {
            if ($p -match '^(BTHENUM|BTHLE|BTHLEDEVICE|BTHHFENUM)\\') { return $true }
            $p = (Get-PnpDeviceProperty -InstanceId $p -KeyName DEVPKEY_Device_Parent -ErrorAction SilentlyContinue).Data
        }
        $false
    }
    if ($btInput) { throw "A Bluetooth keyboard or mouse is in use: $($btInput.FriendlyName -join ', '). Stopping." }
    $rp = Get-ComputerRestorePoint | Where-Object Description -eq 'pre-ApdHciBridge I1'
    if (-not $rp) { 'WARNING: restore point "pre-ApdHciBridge I1" not found; continuing.' }

    # ---- Package and catalog.
    New-Item -ItemType Directory -Force $stage | Out-Null
    Copy-Item (Join-Path $here 'ApdHciBridge.inf') $stage -Force
    $inf = Join-Path $stage 'ApdHciBridge.inf'
    $cat = Join-Path $stage 'ApdHciBridge.cat'
    $cdf = Join-Path $stage 'ApdHciBridge.cdf'
    @"
[CatalogHeader]
Name=ApdHciBridge.cat
ResultDir=$stage
PublicVersion=0x0000001
EncodingType=0x00010001
CATATTR1=0x10010001:OSAttr:2:10.0
[CatalogFiles]
<hash>ApdHciBridge.inf=$inf
"@ | Set-Content -Path $cdf -Encoding ascii
    & $makecat -v $cdf
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $cat)) { throw 'makecat failed' }

    $cert = New-SelfSignedCertificate -Type CodeSigningCert `
        -Subject 'CN=AirPodsDesktop prototype HCI bridge signing (this PC only)' `
        -CertStoreLocation Cert:\CurrentUser\My -KeyExportPolicy NonExportable `
        -KeyAlgorithm RSA -KeyLength 3072 -HashAlgorithm SHA256 -NotAfter (Get-Date).AddYears(20)
    $thumb = $cert.Thumbprint
    "Certificate: $thumb, expires $($cert.NotAfter)"
    try {
        & $signtool sign /fd SHA256 /s My /sha1 $thumb $cat
        if ($LASTEXITCODE -ne 0) { throw 'signtool sign failed' }
    } finally {
        Remove-Item "Cert:\CurrentUser\My\$thumb" -DeleteKey
        'Private key deleted'
    }
    $cer = Join-Path $stage 'ApdHciBridge.cer'
    [IO.File]::WriteAllBytes($cer, $cert.RawData)
    certutil -f -addstore Root $cer | Out-Null
    certutil -f -addstore TrustedPublisher $cer | Out-Null
    'Public certificate added to LocalMachine Root and TrustedPublisher'
    @{ thumbprint = $thumb; oemInf = $null; intelInf = $inf0 } | ConvertTo-Json | Set-Content $stateFile

    & $signtool verify /pa $cat
    if ($LASTEXITCODE -ne 0) { throw 'catalog does not verify' }

    # ---- Driver Store only: no /install, so Windows applies it to nothing by itself.
    $out = pnputil /add-driver $inf
    $out
    $oem = ($out | Select-String -Pattern 'oem\d+\.inf').Matches.Value | Select-Object -First 1
    if (-not $oem) { throw 'pnputil did not report a published name' }
    @{ thumbprint = $thumb; oemInf = $oem; intelInf = $inf0 } | ConvertTo-Json | Set-Content $stateFile
    "Published as $oem"
    "Radio after add-driver (must be unchanged): $(Get-DeviceDriverInf $instance)"

    # ---- The takeover itself: this one devnode only.
    "Installing on $instance ..."
    # bthserv holds the running BTHUSB stack open and vetoes the stop (Kernel-PnP event 225 on
    # 2026-11-30), which leaves the new driver configured but not loaded until a reboot.
    $bthservWasRunning = (Get-Service bthserv).Status -eq 'Running'
    $dependents = @((Get-Service bthserv).DependentServices | Where-Object Status -eq 'Running')
    try {
        Stop-Service bthserv -Force
        Install-DeviceDriver $instance (Join-Path $env:WINDIR "INF\$oem")
    } finally {
        if ($bthservWasRunning) {
            Start-Service bthserv
            $dependents | Start-Service -ErrorAction SilentlyContinue
        }
    }
    $dev = Get-PnpDevice -InstanceId $instance
    "Radio after: $($dev.FriendlyName) service=$($dev.Service) inf=$(Get-DeviceDriverInf $instance) status=$($dev.Status)"
    if ($dev.Service -ne 'WINUSB') { throw 'The radio is not on WinUSB after the install.' }
    'DONE: the radio is on WinUSB. Bluetooth is OFF until the bridge serves it (I5) or you restore.'
} catch {
    "FAILED: $($_.Exception.Message)"
    if ($_.Exception.InnerException) { "  $($_.Exception.InnerException.Message)" }
} finally {
    Stop-Transcript | Out-Null
}

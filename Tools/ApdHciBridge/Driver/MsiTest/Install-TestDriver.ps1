# I3: bind an MSI Mystic Light controller (1462:7D99 or 1462:7D76) to WinUSB.
# Run in an elevated PowerShell. Undo with Uninstall-TestDriver.ps1 in this folder.
#
# What it changes:
#   1. Creates a self-signed code-signing certificate (30 days, code signing EKU only).
#   2. Signs one catalog for ApdWinUsbTest.inf with it, then DELETES the private key, so nothing
#      else can ever be signed with this certificate.
#   3. Adds the public certificate to LocalMachine\Root and LocalMachine\TrustedPublisher.
#   4. Adds the package to the Driver Store and forces it onto the MSI device only.
#
# -BackupDir (or APD_BLUETOOTH_BACKUP): this PC's backup folder, for the state file and log.
# -HardwareId picks the controller; by default the one of 1462:7D99 and 1462:7D76 present.
# -InstanceId picks the device; by default the one present physical device with that ID.
param([string]$BackupDir, [string]$InstanceId, [string]$HardwareId)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
Import-Module (Join-Path $here '..\DeviceDriver.psm1') -Force
$stage = [IO.Path]::GetFullPath((Join-Path $here '..\..\Build\MsiTestPackage'))
$backup = Resolve-BackupDir $BackupDir
$stateFile = Join-Path $backup 'msi-test-driver.state.json'
$hwid = Resolve-KnownHardwareId $HardwareId @('USB\VID_1462&PID_7D99', 'USB\VID_1462&PID_7D76')
$instance = Resolve-UsbInstance $InstanceId $hwid
$makecat = Find-WindowsSdkTool 'makecat.exe'
$signtool = Find-WindowsSdkTool 'signtool.exe'

Start-Transcript -Path (Join-Path $backup 'msi-test-driver-install.log') -Force | Out-Null
try {
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this from an elevated PowerShell.'
    }
    if (Test-Path $stateFile) { throw "Already installed ($stateFile exists). Run Uninstall-TestDriver.ps1 first." }
    $dev = Get-PnpDevice -InstanceId $instance -ErrorAction Stop
    "Device before: $($dev.FriendlyName) service=$($dev.Service) status=$($dev.Status)"

    # Stage the package where the build output lives (ignored by git).
    New-Item -ItemType Directory -Force $stage | Out-Null
    Copy-Item (Join-Path $here 'ApdWinUsbTest.inf') $stage -Force
    $inf = (Resolve-Path (Join-Path $stage 'ApdWinUsbTest.inf')).Path
    $cat = Join-Path $stage 'ApdWinUsbTest.cat'
    $cdf = Join-Path $stage 'ApdWinUsbTest.cdf'
    @"
[CatalogHeader]
Name=ApdWinUsbTest.cat
ResultDir=$stage
PublicVersion=0x0000001
EncodingType=0x00010001
CATATTR1=0x10010001:OSAttr:2:10.0
[CatalogFiles]
<hash>ApdWinUsbTest.inf=$inf
"@ | Set-Content -Path $cdf -Encoding ascii
    & $makecat -v $cdf
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $cat)) { throw 'makecat failed' }

    $cert = New-SelfSignedCertificate -Type CodeSigningCert `
        -Subject 'CN=AirPodsDesktop prototype driver signing (this PC only)' `
        -CertStoreLocation Cert:\CurrentUser\My -KeyExportPolicy NonExportable `
        -KeyAlgorithm RSA -KeyLength 3072 -HashAlgorithm SHA256 -NotAfter (Get-Date).AddDays(30)
    $thumb = $cert.Thumbprint
    "Certificate: $thumb, expires $($cert.NotAfter)"
    try {
        & $signtool sign /fd SHA256 /s My /sha1 $thumb $cat
        if ($LASTEXITCODE -ne 0) { throw 'signtool sign failed' }
    } finally {
        # The key is only ever used for this one catalog.
        Remove-Item "Cert:\CurrentUser\My\$thumb" -DeleteKey
        "Private key deleted"
    }

    $cer = Join-Path $stage 'ApdWinUsbTest.cer'
    [IO.File]::WriteAllBytes($cer, $cert.RawData)
    certutil -f -addstore Root $cer | Out-Null
    certutil -f -addstore TrustedPublisher $cer | Out-Null
    "Public certificate added to LocalMachine Root and TrustedPublisher"
    @{ thumbprint = $thumb; oemInf = $null } | ConvertTo-Json | Set-Content $stateFile

    & $signtool verify /pa $cat
    if ($LASTEXITCODE -ne 0) { throw 'catalog does not verify' }

    $out = pnputil /add-driver $inf
    $out
    $oem = ($out | Select-String -Pattern 'oem\d+\.inf').Matches.Value | Select-Object -First 1
    if (-not $oem) { throw 'pnputil did not report a published name' }
    @{ thumbprint = $thumb; oemInf = $oem } | ConvertTo-Json | Set-Content $stateFile
    "Published as $oem"

    # input.inf outranks a non-WHQL package, so force ours onto devices with this hardware ID.
    # Only one such device exists on this machine.
    Add-Type -Namespace Apd -Name NewDev -MemberDefinition @'
[DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwnd, string hardwareId, string fullInfPath, uint installFlags, out bool rebootRequired);
'@
    $reboot = $false
    if (-not [Apd.NewDev]::UpdateDriverForPlugAndPlayDevicesW([IntPtr]::Zero, $hwid, $inf, 1, [ref]$reboot)) {
        throw "UpdateDriverForPlugAndPlayDevices failed: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
    }
    "Reboot required: $reboot"
    $dev = Get-PnpDevice -InstanceId $instance
    "Device after: $($dev.FriendlyName) service=$($dev.Service) status=$($dev.Status)"
    'DONE'
} catch {
    "FAILED: $($_.Exception.Message)"
} finally {
    Stop-Transcript | Out-Null
}

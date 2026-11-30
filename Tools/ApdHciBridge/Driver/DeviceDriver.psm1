# Per-devnode driver selection (design D2): install the driver from one specific INF on one
# specific device instance, regardless of how Windows would rank it, and touch no other device.
# Uses SetupAPI DiInstallDevice with a driver list built from that single INF.

Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;

public static class ApdDeviceDriver
{
    [StructLayout(LayoutKind.Sequential)]
    struct SP_DEVINFO_DATA { public uint cbSize; public Guid ClassGuid; public uint DevInst; public IntPtr Reserved; }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct SP_DEVINSTALL_PARAMS {
        public uint cbSize; public uint Flags; public uint FlagsEx; public IntPtr hwndParent;
        public IntPtr InstallMsgHandler; public IntPtr InstallMsgHandlerContext; public IntPtr FileQueue;
        public UIntPtr ClassInstallReserved; public uint Reserved;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string DriverPath;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct SP_DRVINFO_DATA {
        public uint cbSize; public uint DriverType; public UIntPtr Reserved;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string Description;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string MfgName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string ProviderName;
        // FILETIME as two DWORDs: Windows PowerShell 5.1 (.NET Framework) has two FILETIME
        // types, so naming one is ambiguous there.
        public uint DriverDateLow; public uint DriverDateHigh; public ulong DriverVersion;
    }

    const uint SPDIT_COMPATDRIVER = 2;
    const uint DI_ENUMSINGLEINF = 0x00010000;
    const uint DI_FLAGSEX_ALLOWEXCLUDEDDRVS = 0x00000800;

    [DllImport("setupapi.dll", SetLastError = true)]
    static extern IntPtr SetupDiCreateDeviceInfoList(IntPtr classGuid, IntPtr hwnd);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
    [DllImport("setupapi.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool SetupDiOpenDeviceInfoW(IntPtr set, string instanceId, IntPtr hwnd, uint flags, ref SP_DEVINFO_DATA dev);
    [DllImport("setupapi.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool SetupDiGetDeviceInstallParamsW(IntPtr set, ref SP_DEVINFO_DATA dev, ref SP_DEVINSTALL_PARAMS p);
    [DllImport("setupapi.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool SetupDiSetDeviceInstallParamsW(IntPtr set, ref SP_DEVINFO_DATA dev, ref SP_DEVINSTALL_PARAMS p);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiBuildDriverInfoList(IntPtr set, ref SP_DEVINFO_DATA dev, uint type);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiDestroyDriverInfoList(IntPtr set, ref SP_DEVINFO_DATA dev, uint type);
    [DllImport("setupapi.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool SetupDiEnumDriverInfoW(IntPtr set, ref SP_DEVINFO_DATA dev, uint type, uint index, ref SP_DRVINFO_DATA drv);
    [DllImport("newdev.dll", SetLastError = true)]
    static extern bool DiInstallDevice(IntPtr hwnd, IntPtr set, ref SP_DEVINFO_DATA dev, ref SP_DRVINFO_DATA drv, uint flags, out bool reboot);

    static Win32Exception Fail(string what) { return new Win32Exception(Marshal.GetLastWin32Error(), what + " failed"); }

    // Lists the driver nodes the INF offers for the device, without installing anything.
    public static string[] Candidates(string instanceId, string infPath) { return Run(instanceId, infPath, false); }

    // Installs the first (only) driver node the INF offers for the device. Returns its description.
    public static string Install(string instanceId, string infPath) { return Run(instanceId, infPath, true)[0]; }

    static string[] Run(string instanceId, string infPath, bool install)
    {
        IntPtr set = SetupDiCreateDeviceInfoList(IntPtr.Zero, IntPtr.Zero);
        if (set == new IntPtr(-1)) throw Fail("SetupDiCreateDeviceInfoList");
        try {
            var dev = new SP_DEVINFO_DATA(); dev.cbSize = (uint)Marshal.SizeOf(dev);
            if (!SetupDiOpenDeviceInfoW(set, instanceId, IntPtr.Zero, 0, ref dev)) throw Fail("SetupDiOpenDeviceInfo");

            var p = new SP_DEVINSTALL_PARAMS(); p.cbSize = (uint)Marshal.SizeOf(p);
            if (!SetupDiGetDeviceInstallParamsW(set, ref dev, ref p)) throw Fail("SetupDiGetDeviceInstallParams");
            p.DriverPath = infPath;
            p.Flags |= DI_ENUMSINGLEINF;
            p.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
            if (!SetupDiSetDeviceInstallParamsW(set, ref dev, ref p)) throw Fail("SetupDiSetDeviceInstallParams");

            if (!SetupDiBuildDriverInfoList(set, ref dev, SPDIT_COMPATDRIVER)) throw Fail("SetupDiBuildDriverInfoList");
            try {
                var names = new System.Collections.Generic.List<string>();
                var first = new SP_DRVINFO_DATA();
                for (uint i = 0; ; i++) {
                    var drv = new SP_DRVINFO_DATA(); drv.cbSize = (uint)Marshal.SizeOf(drv);
                    if (!SetupDiEnumDriverInfoW(set, ref dev, SPDIT_COMPATDRIVER, i, ref drv)) break;
                    if (i == 0) first = drv;
                    names.Add(drv.Description + " (" + drv.ProviderName + ")");
                }
                if (names.Count == 0) throw new InvalidOperationException("the INF offers no driver for this device: " + infPath);
                if (install) {
                    bool reboot;
                    if (!DiInstallDevice(IntPtr.Zero, set, ref dev, ref first, 0, out reboot)) throw Fail("DiInstallDevice");
                    names[0] += reboot ? " [reboot required]" : "";
                }
                return names.ToArray();
            } finally {
                SetupDiDestroyDriverInfoList(set, ref dev, SPDIT_COMPATDRIVER);
            }
        } finally {
            SetupDiDestroyDeviceInfoList(set);
        }
    }
}
'@

function Get-DeviceDriverCandidates([string]$InstanceId, [string]$InfPath) {
    [ApdDeviceDriver]::Candidates($InstanceId, $InfPath)
}

function Install-DeviceDriver([string]$InstanceId, [string]$InfPath) {
    [ApdDeviceDriver]::Install($InstanceId, $InfPath)
}

function Get-DeviceDriverInf([string]$InstanceId) {
    (Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName DEVPKEY_Device_DriverInfPath).Data
}

# Machine-specific values. The scripts used to hard-code the first PC's radio instance and
# backup folder; they now take parameters and find the rest at run time.

# The folder that holds RESCUE.txt, the driver backup and the scripts' state files and logs.
# From -BackupDir, else the APD_BLUETOOTH_BACKUP environment variable. It must already exist:
# it is made (with RESCUE.txt) during the backup step, before anything is changed.
function Resolve-BackupDir([string]$Path) {
    if (-not $Path) { $Path = $env:APD_BLUETOOTH_BACKUP }
    if (-not $Path) {
        throw 'Pass -BackupDir <folder with RESCUE.txt and the driver backup>, or set APD_BLUETOOTH_BACKUP.'
    }
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) { throw "Backup folder '$Path' does not exist." }
    (Resolve-Path -LiteralPath $Path).Path
}

# True when the devnode sits below a PCI host controller, i.e. it is the physical device. The
# copy usbip-win2 presents sits below a root-enumerated virtual host controller, with no PCI
# ancestor. Both have the same hardware ID.
function Test-PhysicalUsbDevice([string]$InstanceId) {
    $p = $InstanceId
    for ($i = 0; $i -lt 16 -and $p; $i++) {
        if ($p -match '^PCI\\') { return $true }
        $p = (Get-PnpDeviceProperty -InstanceId $p -KeyName DEVPKEY_Device_Parent -ErrorAction SilentlyContinue).Data
    }
    $false
}

# The instance ID to act on: -InstanceId when given (it must exist), else the one present
# device with this hardware ID (for example USB\VID_8087&PID_0033), physical unless -Virtual.
function Resolve-UsbInstance([string]$InstanceId, [string]$HardwareId, [switch]$Virtual) {
    if ($InstanceId) {
        Get-PnpDevice -InstanceId $InstanceId -ErrorAction Stop | Out-Null
        return $InstanceId
    }
    $kind = if ($Virtual) { 'virtual' } else { 'physical' }
    $prefix = '^' + [regex]::Escape($HardwareId) + '\\'
    $found = @(Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match $prefix } |
        Where-Object { (Test-PhysicalUsbDevice $_.InstanceId) -ne [bool]$Virtual })
    if ($found.Count -ne 1) {
        throw "Expected one present $kind $HardwareId device, found $($found.Count). Pass -InstanceId."
    }
    $found[0].InstanceId
}

# The radios route C knows how to take over (Docs/Research/AapAccess.md 8.5 Intel, 8.26
# MediaTek). HardwareId: the radio's devnode (for a composite device, its Bluetooth function).
# Provider: the vendor package's provider, which the restore goes back to. Inf: the takeover INF
# in Driver/Takeover. State: the state file in the backup folder (the Intel name predates the
# profiles and stays, so older state files keep working). UsbIp: the VID:PID usbip prints.
$RadioProfiles = [ordered]@{
    Intel    = @{ Name = 'Intel'; HardwareId = 'USB\VID_8087&PID_0033'; Provider = '^Intel'
                  Inf = 'ApdHciBridge.inf'; State = 'intel-takeover.state.json'; UsbIp = '8087:0033' }
    MediaTek = @{ Name = 'MediaTek'; HardwareId = 'USB\VID_0E8D&PID_0616&MI_00'; Provider = '^Mediatek'
                  Inf = 'ApdHciBridgeMediaTek.inf'; State = 'mediatek-takeover.state.json'; UsbIp = '0e8d:0616' }
}

# The profile for -Radio, or else the one known radio present on this PC as a physical device.
function Get-RadioProfile([string]$Radio) {
    if ($Radio) {
        if (-not $RadioProfiles.Contains($Radio)) {
            throw "Unknown radio '$Radio'; known: $($RadioProfiles.Keys -join ', ')."
        }
        return $RadioProfiles[$Radio]
    }
    $present = @($RadioProfiles.Values | Where-Object {
            $prefix = '^' + [regex]::Escape($_.HardwareId) + '\\'
            @(Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match $prefix } |
                Where-Object { Test-PhysicalUsbDevice $_.InstanceId }).Count -gt 0
        })
    if ($present.Count -ne 1) {
        throw "Found $($present.Count) known radio(s) on this PC; pass -Radio ($($RadioProfiles.Keys -join ' or '))."
    }
    $present[0]
}

# -HardwareId when given, else the one of $Known that a present physical device has.
function Resolve-KnownHardwareId([string]$HardwareId, [string[]]$Known) {
    if ($HardwareId) { return $HardwareId }
    $present = @($Known | Where-Object {
            $prefix = '^' + [regex]::Escape($_) + '\\'
            @(Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match $prefix } |
                Where-Object { Test-PhysicalUsbDevice $_.InstanceId }).Count -gt 0
        })
    if ($present.Count -ne 1) { throw "Found $($present.Count) of $($Known -join ', '); pass -HardwareId." }
    $present[0]
}

# The newest Windows SDK copy of a tool such as makecat.exe or signtool.exe.
function Find-WindowsSdkTool([string]$Name) {
    $tool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\$Name" -ErrorAction SilentlyContinue |
        Where-Object { $_.Directory.Parent.Name -match '^\d+(\.\d+)+$' } |
        Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1
    if (-not $tool) { throw "$Name not found; install the Windows SDK." }
    $tool.FullName
}

Export-ModuleMember -Function Get-DeviceDriverCandidates, Install-DeviceDriver, Get-DeviceDriverInf,
    Resolve-BackupDir, Test-PhysicalUsbDevice, Resolve-UsbInstance, Find-WindowsSdkTool, Get-RadioProfile,
    Resolve-KnownHardwareId

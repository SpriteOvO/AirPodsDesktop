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

Export-ModuleMember -Function Get-DeviceDriverCandidates, Install-DeviceDriver, Get-DeviceDriverInf

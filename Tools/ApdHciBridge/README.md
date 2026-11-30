# ApdHciBridge (prototype)

Route C prototype from `Docs/Research/AapAccess.md` section 8. Exports one USB device that is
bound to WinUSB over USB/IP (protocol 1.1.1) on `127.0.0.1`, so the usbip-win2 client can attach
it as a virtual device. It forwards traffic transparently, isochronous transfers (SCO audio for
HFP) included, can trace HCI metadata, and with `--inject-aap` opens its own AAP channel to the
AirPods next to Windows' connections (step I8).

Not part of the AirPodsDesktop build. Build it on its own:

```powershell
cmake -S Tools/ApdHciBridge -B Tools/ApdHciBridge/Build -G "Visual Studio 17 2022" -A x64
cmake --build Tools/ApdHciBridge/Build --config RelWithDebInfo
ctest --test-dir Tools/ApdHciBridge/Build -C RelWithDebInfo --output-on-failure
```

## Use

```powershell
ApdHciBridge --list                      # present devices bound to WinUSB
ApdHciBridge --instance "<PnP instance id>" --verbose
& "C:\Program Files\USBip\usbip.exe" list -r 127.0.0.1
& "C:\Program Files\USBip\usbip.exe" attach -r 127.0.0.1 -b 1-1
& "C:\Program Files\USBip\usbip.exe" detach --all
```

The bridge refuses to open a device whose function driver is not WinUSB, and it only listens on
the loopback interface. It logs metadata (sequence numbers, endpoints, lengths, status), never
transfer payloads.

`--persist` keeps the bridge running when the device goes away (disable, sleep, re-enumeration):
it drops the session, waits for the device and serves it again. The usbip-win2 client retries
the attach by itself, so the virtual radio comes back without anyone running `attach`. `--log
FILE` appends the log to a file. `Driver/Takeover/Install-BridgeTask.ps1` runs the bridge
this way at startup as SYSTEM and makes the attach persistent (`usbip port --stash`);
`Uninstall-BridgeTask.ps1` removes it.

`--hci-trace` adds one line per HCI command and event: its name, plus only the fields that
`Source/HciTrace.cpp` names explicitly (status, connection handle, link type, disconnect
reason, scan and sniff modes). Addresses, keys, names, class of device and advertising data are
never decoded. Completed-packet counts and advertising reports are counted and summarized
every 5 s instead of logged one by one. It also logs the L2CAP signaling commands in ACL data
(command, identifier, PSM, CIDs, result), only on connection handles the session saw open; every
other ACL frame, SMP included, is only counted.

`--inject-aap AA:BB:CC:DD:EE:FF [--aap-hold SECONDS] [--aap-mask HHHHHHHH]` (step I8) reserves
one ACL buffer from the host and, once the link to that address is encrypted, opens PSM 0x1001
on local CID 0xFFFF, sends the AAP handshake and the notification subscription (mask `FFFFFFFF`
by default: AirPods 5 sends no battery report with `FFFFFEFF`), holds the channel and closes it;
the host never sees the proxy's signaling or data. `Install-BridgeTask.ps1 -InjectAap` reads the
address from the paired AirPods. The address is never logged; the log has states, CIDs, results,
AAP opcodes and lengths, and decoded battery levels only. See `Source/AapInjector.h` for the
rules.

With `--inject-aap` the app's pipe stays up for the whole process, not only while the radio is
served, and its status carries a radio state: serving, unavailable, or bound to another driver.
The last one is risk R15, a vendor package from Windows Update replacing the takeover. The app
then shows a notification and a tray item that runs `Repair-Takeover.ps1` elevated (8.25). The
bridge only reports; it never changes a driver.

`--pace-sco` (experimental, 8.24) holds SCO OUT transfers back to the rate SCO IN arrives at.
Through the bridge the host sends voice about 25% faster than the air interface drains it, and
the controller drops the surplus with `Data_Buffer_Overflow`; pacing slows the host's clock
instead. `Install-BridgeTask.ps1 -PaceSco` turns it on, and the 5 s isochronous summary then
adds a `sco pacing` line. See `Source/ScoPacer.h` for the rules.

## Driver scripts

`Driver/Takeover` and `Driver/MsiTest` hold no machine-specific values. A radio profile in
`Driver/DeviceDriver.psm1` names what differs between radios: the devnode's hardware ID (for the
MediaTek RZ616 the Bluetooth function `MI_00` of a composite device), the vendor package's
provider, the takeover INF, the state file and the VID:PID usbip shows. The profiles are
`Intel` (`8087:0033`, `ApdHciBridge.inf`) and `MediaTek` (`0E8D:0616`, `ApdHciBridgeMediaTek.inf`);
each script takes `-Radio`, and without it uses the one known radio present on the PC.

Each script takes `-BackupDir`, the folder that holds `RESCUE.txt`, the scripts' state files and
transcripts; setting `APD_BLUETOOTH_BACKUP` once per machine does the same. `Backup-Radio.ps1`
makes that folder before a takeover: driver and device lists, the vendor package exported with
`pnputil /export-driver`, registry exports, a restore point and `RESCUE.txt`. The folder holds
the PC's Bluetooth address, so it stays outside the repository. The device is the one present
physical device with the profile's hardware ID (`1462:7D99` or `1462:7D76` for the MSI test),
told apart from the usbip-win2 copy by its PCI host controller; `-InstanceId` overrides that.
`Install-Takeover.ps1` records which vendor package (`oemNN.inf`) the radio was on, and
`Restore-VendorDriver.ps1` (formerly `Restore-IntelDriver.ps1`) goes back to it (`-VendorInf`
overrides; a state file without it falls back to the one package from the vendor in the Driver
Store that fits the radio). The Windows SDK tools are the newest installed.

A radio that is a composite function has no `GUID_DEVINTERFACE_USB_DEVICE` interface (usbhub
registers that only for the device), so `ApdHciBridgeMediaTek.inf` makes WinUSB register the
bridge's own interface GUID `{5A782440-F118-4820-96D4-3C257DF185F8}`, and the bridge looks a
device up by either.

`Install-BridgeTask.ps1` also puts `Repair-Takeover.ps1`, `DeviceDriver.psm1` and
`takeover.json` (the radio and the takeover package recorded by `Install-Takeover.ps1`) in
`%ProgramFiles%\ApdHciBridge`, which only administrators can write. The repair selects that
package on the radio again and exits 0 (done), 3 (done, reboot needed), 2 (nothing to repair) or
1 (failed; `logs\repair.log`). The takeover certificate is valid for 20 years so the same
unsigned-timestamp catalog still installs later; its private key is deleted right after signing.

## Layout

| File | Role |
|---|---|
| `Source/UsbIpProtocol.*` | Pure USB/IP codec (the future `apd_usbip`) |
| `Source/UsbDescriptors.*` | Pure descriptor parser; routes endpoints to interfaces |
| `Source/WinUsbDevice.*` | WinUSB device: open by instance ID, interfaces, alternate settings |
| `Source/UsbIpServer.*` | TCP server, URB dispatch, unlink, I/O completion port, isochronous transfers through WinUSB |
| `Source/HciTrace.*` | Pure HCI metadata decoder (allowlist) and the noisy-packet summarizer |
| `Tests/UsbIpProtocolTests.cpp` | Codec and parser tests (kernel doc captures, measured descriptors) |
| `Tests/HciTraceTests.cpp` | Decoder tests, including that addresses and keys stay out of the log |
| `Source/AapInjector.*` | Pure I8 proxy: credit reservation, L2CAP channel, AAP handshake |
| `Tests/AapInjectorTests.cpp` | Proxy tests: credits, fragments, filtering, the whole channel, failures |
| `Source/ScoPacer.*` | Pure SCO OUT pacer: IN-clocked credit, held queue, stale and overflow rules |
| `Tests/ScoPacerTests.cpp` | Pacer tests, including the measured HFP rates |

Protocol facts come from the Linux kernel USB/IP protocol document and the uapi header; no
Linux code is used. The special control requests (clear halt, set interface, set
configuration, port reset) follow the behaviour of the Linux stub driver. WinUSB cannot change
the configuration or reset the port, so those report success only when that is harmless; see
the comments in `UsbIpServer.cpp`.

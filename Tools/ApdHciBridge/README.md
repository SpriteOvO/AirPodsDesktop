# ApdHciBridge (prototype)

Route C prototype from `Docs/Research/AapAccess.md` section 8. Exports one USB device that is
bound to WinUSB over USB/IP (protocol 1.1.1) on `127.0.0.1`, so the usbip-win2 client can attach
it as a virtual device. This stage forwards traffic transparently: it has no HCI parsing and no
injection yet, and isochronous transfers are not implemented.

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

## Layout

| File | Role |
|---|---|
| `Source/UsbIpProtocol.*` | Pure USB/IP codec (the future `apd_usbip`) |
| `Source/UsbDescriptors.*` | Pure descriptor parser; routes endpoints to interfaces |
| `Source/WinUsbDevice.*` | WinUSB device: open by instance ID, interfaces, alternate settings |
| `Source/UsbIpServer.*` | TCP server, URB dispatch, unlink, I/O completion port |
| `Tests/UsbIpProtocolTests.cpp` | Codec and parser tests (kernel doc captures, measured descriptors) |

Protocol facts come from the Linux kernel USB/IP protocol document and the uapi header; no
Linux code is used. The special control requests (clear halt, set interface, set
configuration, port reset) follow the behaviour of the Linux stub driver. WinUSB cannot change
the configuration or reset the port, so those report success only when that is harmless; see
the comments in `UsbIpServer.cpp`.

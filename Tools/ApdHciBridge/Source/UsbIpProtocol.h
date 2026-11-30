//
// USB/IP wire format (protocol version 1.1.1), server side.
//
// Layout facts come from the Linux kernel's USB/IP protocol document
// (https://docs.kernel.org/usb/usbip_protocol.html) and the uapi header that defines the
// transfer flags. No Linux code is used. All multi-byte fields are big-endian except the
// 8 setup bytes, which are the raw USB setup packet (little-endian fields).
//
// This file is pure: no platform headers, so it can be unit-tested anywhere.
//

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace UsbIp {

inline constexpr uint16_t kProtocolVersion = 0x0111;
inline constexpr uint16_t kDefaultPort = 3240;

inline constexpr size_t kOpHeaderSize = 8;
inline constexpr size_t kBusIdSize = 32;
inline constexpr size_t kPathSize = 256;
inline constexpr size_t kUrbHeaderSize = 48;
inline constexpr size_t kIsoDescriptorSize = 16;

// A cap on one URB's data stage, so a malformed length cannot make us allocate gigabytes.
inline constexpr uint32_t kMaxTransferLength = 16 * 1024 * 1024;

enum class OpCode : uint16_t {
    ReqDevList = 0x8005,
    RepDevList = 0x0005,
    ReqImport = 0x8003,
    RepImport = 0x0003,
};

enum class Command : uint32_t {
    CmdSubmit = 1,
    CmdUnlink = 2,
    RetSubmit = 3,
    RetUnlink = 4,
};

inline constexpr uint32_t kDirOut = 0;
inline constexpr uint32_t kDirIn = 1;

// transfer_flags bits (uapi usbip.h).
inline constexpr uint32_t kUrbShortNotOk = 0x0001;
inline constexpr uint32_t kUrbIsoAsap = 0x0002;
inline constexpr uint32_t kUrbZeroPacket = 0x0040;
inline constexpr uint32_t kUrbDirIn = 0x0200;

// Linux usb_device_speed values used on the wire.
enum class Speed : uint32_t {
    Unknown = 0,
    Low = 1,
    Full = 2,
    High = 3,
    Wireless = 4,
    Super = 5,
    SuperPlus = 6,
};

// Linux errno values carried (negated) in RET_SUBMIT / RET_UNLINK status.
namespace Errno {
inline constexpr int32_t kNoEnt = -2;
inline constexpr int32_t kIo = -5;
inline constexpr int32_t kXDev = -18; // Linux reports a missed isochronous packet this way
inline constexpr int32_t kNoDev = -19;
inline constexpr int32_t kInval = -22;
inline constexpr int32_t kPipe = -32;
inline constexpr int32_t kNoSys = -38;
inline constexpr int32_t kProto = -71;
inline constexpr int32_t kOverflow = -75;
inline constexpr int32_t kConnReset = -104;
inline constexpr int32_t kShutdown = -108;
inline constexpr int32_t kTimedOut = -110;
} // namespace Errno

struct OpHeader {
    uint16_t version{};
    uint16_t code{};
    uint32_t status{};
};

struct InterfaceInfo {
    uint8_t interfaceClass{};
    uint8_t interfaceSubClass{};
    uint8_t interfaceProtocol{};
};

struct ExportedDevice {
    std::string path;
    std::string busId;
    uint32_t busNum{};
    uint32_t devNum{};
    Speed speed{Speed::Unknown};
    uint16_t idVendor{};
    uint16_t idProduct{};
    uint16_t bcdDevice{};
    uint8_t deviceClass{};
    uint8_t deviceSubClass{};
    uint8_t deviceProtocol{};
    uint8_t configurationValue{};
    uint8_t numConfigurations{};
    std::vector<InterfaceInfo> interfaces;

    uint32_t DevId() const
    {
        return (busNum << 16) | (devNum & 0xFFFF);
    }
};

struct BasicHeader {
    Command command{};
    uint32_t seqnum{};
    uint32_t devId{};
    uint32_t direction{};
    uint32_t ep{};
};

struct CmdSubmit {
    BasicHeader base;
    uint32_t transferFlags{};
    uint32_t transferBufferLength{};
    uint32_t startFrame{};
    uint32_t numberOfPackets{};
    uint32_t interval{};
    std::array<uint8_t, 8> setup{};

    // Linux marks a non-isochronous URB with 0xFFFFFFFF; some clients send 0.
    bool HasIsoPackets() const
    {
        return numberOfPackets != 0 && numberOfPackets != 0xFFFFFFFF;
    }
};

struct CmdUnlink {
    BasicHeader base;
    uint32_t unlinkSeqnum{};
};

struct RetSubmit {
    uint32_t seqnum{};
    int32_t status{};
    uint32_t actualLength{};
    uint32_t startFrame{};
    uint32_t numberOfPackets{};
    uint32_t errorCount{};
};

// One entry of the iso_packet_descriptor array that follows the transfer buffer of an
// isochronous CMD_SUBMIT and RET_SUBMIT: four big-endian 32-bit fields, 16 bytes.
struct IsoPacketDescriptor {
    uint32_t offset{};
    uint32_t length{};
    uint32_t actualLength{};
    int32_t status{};
};

struct RetUnlink {
    uint32_t seqnum{};
    int32_t status{};
};

struct SetupPacket {
    uint8_t requestType{};
    uint8_t request{};
    uint16_t value{};
    uint16_t index{};
    uint16_t length{};

    bool IsDeviceToHost() const
    {
        return (requestType & 0x80) != 0;
    }
    uint8_t Recipient() const
    {
        return requestType & 0x1F;
    }
};

// Control requests that a USB/IP server performs through its own USB API instead of passing
// them to the device as-is. The conditions match the Linux stub driver's behaviour.
enum class SpecialRequest {
    None,
    ClearEndpointHalt, // CLEAR_FEATURE(ENDPOINT_HALT), recipient endpoint
    SetInterface,      // SET_INTERFACE, recipient interface
    SetConfiguration,  // SET_CONFIGURATION, recipient device
    ResetDevice,       // SET_FEATURE(PORT_RESET), hub-class port request
};

std::optional<OpHeader> ParseOpHeader(std::span<const uint8_t> bytes);
std::string ParseBusId(std::span<const uint8_t> bytes);

std::vector<uint8_t> EncodeDevListReply(const std::vector<ExportedDevice> &devices);
// nullptr encodes the failure reply (status 1, header only).
std::vector<uint8_t> EncodeImportReply(const ExportedDevice *device);

std::optional<BasicHeader> ParseBasicHeader(std::span<const uint8_t> bytes);
CmdSubmit ParseCmdSubmit(std::span<const uint8_t> header48);
CmdUnlink ParseCmdUnlink(std::span<const uint8_t> header48);

// bytes.size() must be a multiple of kIsoDescriptorSize; a trailing partial entry is ignored.
std::vector<IsoPacketDescriptor> ParseIsoDescriptors(std::span<const uint8_t> bytes);

// The server leaves devid, direction and ep at 0 in replies, as the protocol requires.
// An isochronous reply must carry exactly ret.numberOfPackets descriptors after the data: the
// client reads that many, so a reply without them desynchronizes the stream.
std::vector<uint8_t> EncodeRetSubmit(
    const RetSubmit &ret, std::span<const uint8_t> inData,
    std::span<const IsoPacketDescriptor> iso = {});

// RET_SUBMIT for an isochronous URB that failed as a whole: no data, every packet reported with
// actual_length 0 and `status`, error_count = number of packets.
std::vector<uint8_t> EncodeIsoFailure(
    uint32_t seqnum, int32_t status, uint32_t startFrame,
    std::span<const IsoPacketDescriptor> requested);

// What the host controller reported for one packet of a completed isochronous IN transfer:
// where in the transfer buffer the packet landed, how many bytes arrived, and an errno.
struct IsoPacketResult {
    uint32_t offset{};
    uint32_t length{};
    int32_t status{};
};

// RET_SUBMIT for a completed isochronous IN URB. As on Linux, the data of all packets is sent
// back to back (actual_length bytes in total) and the client spreads it to the packet offsets
// from the descriptors. Each packet's bytes are clamped to what the client asked for and to the
// buffer; a packet without a result counts as failed with kProto.
std::vector<uint8_t> EncodeIsoInCompletion(
    uint32_t seqnum, uint32_t startFrame, std::span<const IsoPacketDescriptor> requested,
    std::span<const IsoPacketResult> results, std::span<const uint8_t> buffer);

// RET_SUBMIT for a completed isochronous OUT URB: every packet sent in full.
std::vector<uint8_t> EncodeIsoOutCompletion(
    uint32_t seqnum, uint32_t startFrame, std::span<const IsoPacketDescriptor> requested);
std::vector<uint8_t> EncodeRetUnlink(const RetUnlink &ret);

SetupPacket ParseSetup(const std::array<uint8_t, 8> &raw);
SpecialRequest ClassifySetup(const SetupPacket &setup);

// The bmRequestType to send for a vendor OUT request that WinUSB would refuse: its recipient
// field holds a reserved value (4-31), or it names an endpoint while wIndex is not one of
// `endpoints` (the device's endpoint addresses). It keeps direction and type and becomes a
// device request. MediaTek's drivers write chip registers this way, carrying the register
// address in wValue/wIndex: Linux with 0x5E, the Windows driver with 0x42; WinUSB refuses
// them with ERROR_INVALID_PARAMETER (Docs/Research/AapAccess.md 8.27). IN requests are left
// alone: the RZ616 does read the recipient there (bRequest 1 to the device is its WMT event
// read, to an endpoint a register read). Device, not interface: WinUSB rewrites the low byte
// of wIndex for interface requests. nullopt for every other request, which goes out
// unchanged.
std::optional<uint8_t>
VendorRecipientRewrite(uint8_t requestType, uint16_t index, std::span<const uint8_t> endpoints);

// MediaTek only (--mediatek): whether a request is the driver's USB-side ("uhw") register read,
// a vendor IN request with bRequest 1, wLength 4, and a reserved recipient or an endpoint that
// wIndex does not name (0xDE on Linux, 0xC2 on Windows). WinUSB never completes it. The chip
// also reads registers with 0xC0 / bRequest 0x63 (Linux's reg_read, the same wValue/wIndex
// address split; btmtk.h lists 0x70010200, read that way, under its UHW register mapping), so
// the bridge sends it that way instead (8.27).
bool IsMediaTekUhwRead(const SetupPacket &setup, std::span<const uint8_t> endpoints);
inline constexpr uint8_t kMediaTekRegReadType = 0xC0;
inline constexpr uint8_t kMediaTekRegReadRequest = 0x63;

} // namespace UsbIp

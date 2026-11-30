//
// Minimal USB 2.0 descriptor parsing: enough to export a device over USB/IP and to route
// each endpoint to the interface that owns it. Pure, no platform headers.
//

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace UsbDesc {

enum class TransferType : uint8_t {
    Control = 0,
    Isochronous = 1,
    Bulk = 2,
    Interrupt = 3,
};

struct DeviceDescriptor {
    uint16_t bcdUsb{};
    uint8_t deviceClass{};
    uint8_t deviceSubClass{};
    uint8_t deviceProtocol{};
    uint8_t maxPacketSize0{};
    uint16_t idVendor{};
    uint16_t idProduct{};
    uint16_t bcdDevice{};
    uint8_t numConfigurations{};
};

struct Endpoint {
    uint8_t address{};
    TransferType type{};
    uint16_t maxPacketSize{};
    uint8_t interval{};

    bool IsIn() const
    {
        return (address & 0x80) != 0;
    }
};

struct AltSetting {
    uint8_t alternateSetting{};
    uint8_t interfaceClass{};
    uint8_t interfaceSubClass{};
    uint8_t interfaceProtocol{};
    std::vector<Endpoint> endpoints;
};

struct Interface {
    uint8_t number{};
    std::vector<AltSetting> altSettings; // in descriptor order; alt 0 first in practice
};

struct Configuration {
    uint8_t configurationValue{};
    uint8_t attributes{};
    std::vector<Interface> interfaces; // in order of first appearance
};

std::optional<DeviceDescriptor> ParseDeviceDescriptor(std::span<const uint8_t> bytes);

// Returns nullopt for a truncated or malformed descriptor set instead of reading past its end.
std::optional<Configuration> ParseConfiguration(std::span<const uint8_t> bytes);

const Interface *FindInterface(const Configuration &config, uint8_t number);
const AltSetting *FindAltSetting(const Interface &iface, uint8_t alternateSetting);

} // namespace UsbDesc

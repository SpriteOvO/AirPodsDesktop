#include "UsbDescriptors.h"

namespace UsbDesc {

namespace {

constexpr uint8_t kTypeDevice = 0x01;
constexpr uint8_t kTypeConfiguration = 0x02;
constexpr uint8_t kTypeInterface = 0x04;
constexpr uint8_t kTypeEndpoint = 0x05;

uint16_t Le16(std::span<const uint8_t> b, size_t offset)
{
    return static_cast<uint16_t>(b[offset] | (b[offset + 1] << 8));
}

} // namespace

std::optional<DeviceDescriptor> ParseDeviceDescriptor(std::span<const uint8_t> b)
{
    if (b.size() < 18 || b[0] < 18 || b[1] != kTypeDevice) {
        return std::nullopt;
    }
    DeviceDescriptor d;
    d.bcdUsb = Le16(b, 2);
    d.deviceClass = b[4];
    d.deviceSubClass = b[5];
    d.deviceProtocol = b[6];
    d.maxPacketSize0 = b[7];
    d.idVendor = Le16(b, 8);
    d.idProduct = Le16(b, 10);
    d.bcdDevice = Le16(b, 12);
    d.numConfigurations = b[17];
    return d;
}

std::optional<Configuration> ParseConfiguration(std::span<const uint8_t> b)
{
    if (b.size() < 9 || b[0] < 9 || b[1] != kTypeConfiguration) {
        return std::nullopt;
    }
    const size_t total = Le16(b, 2);
    if (total > b.size() || total < 9) {
        return std::nullopt;
    }

    Configuration config;
    config.configurationValue = b[5];
    config.attributes = b[7];

    AltSetting *currentAlt = nullptr;
    size_t pos = b[0];
    while (pos < total) {
        if (pos + 2 > total) {
            return std::nullopt;
        }
        const uint8_t len = b[pos];
        const uint8_t type = b[pos + 1];
        if (len < 2 || pos + len > total) {
            return std::nullopt;
        }

        if (type == kTypeInterface) {
            if (len < 9) {
                return std::nullopt;
            }
            const uint8_t number = b[pos + 2];
            Interface *iface = nullptr;
            for (auto &i : config.interfaces) {
                if (i.number == number) {
                    iface = &i;
                }
            }
            if (iface == nullptr) {
                iface = &config.interfaces.emplace_back();
                iface->number = number;
            }
            AltSetting alt;
            alt.alternateSetting = b[pos + 3];
            alt.interfaceClass = b[pos + 5];
            alt.interfaceSubClass = b[pos + 6];
            alt.interfaceProtocol = b[pos + 7];
            currentAlt = &iface->altSettings.emplace_back(alt);
        }
        else if (type == kTypeEndpoint) {
            if (len < 7 || currentAlt == nullptr) {
                return std::nullopt;
            }
            Endpoint ep;
            ep.address = b[pos + 2];
            ep.type = static_cast<TransferType>(b[pos + 3] & 0x03);
            ep.maxPacketSize = static_cast<uint16_t>(Le16(b, pos + 4) & 0x07FF);
            ep.interval = b[pos + 6];
            currentAlt->endpoints.push_back(ep);
        }
        // Class-specific and other descriptors (HID 0x21, IAD 0x0B, ...) are skipped.
        pos += len;
    }
    return config;
}

const Interface *FindInterface(const Configuration &config, uint8_t number)
{
    for (const auto &i : config.interfaces) {
        if (i.number == number) {
            return &i;
        }
    }
    return nullptr;
}

const AltSetting *FindAltSetting(const Interface &iface, uint8_t alternateSetting)
{
    for (const auto &a : iface.altSettings) {
        if (a.alternateSetting == alternateSetting) {
            return &a;
        }
    }
    return nullptr;
}

} // namespace UsbDesc

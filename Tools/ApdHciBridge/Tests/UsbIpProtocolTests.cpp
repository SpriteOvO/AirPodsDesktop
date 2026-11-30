//
// Self-contained tests for the pure USB/IP codec and descriptor parser.
// Test vectors:
//   - the CmdIntrIN / RetIntrIn example captures in the Linux kernel's USB/IP protocol
//     document (https://docs.kernel.org/usb/usbip_protocol.html), used as protocol facts;
//   - descriptors read on the development machine on 2026-11-30 (Docs/Research/AapAccess.md
//     section 8.8 for the Intel radio; the MSI Mystic Light controller for I3).
//

#include "UsbDescriptors.h"
#include "UsbIpProtocol.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);          \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (false)

std::vector<uint8_t> Hex(const std::string &text)
{
    std::vector<uint8_t> out;
    int nibbles = 0;
    uint8_t cur = 0;
    for (char c : text) {
        int v = -1;
        if (c >= '0' && c <= '9') {
            v = c - '0';
        }
        else if (c >= 'a' && c <= 'f') {
            v = c - 'a' + 10;
        }
        else if (c >= 'A' && c <= 'F') {
            v = c - 'A' + 10;
        }
        if (v < 0) {
            continue;
        }
        cur = static_cast<uint8_t>((cur << 4) | v);
        if (++nibbles == 2) {
            out.push_back(cur);
            nibbles = 0;
            cur = 0;
        }
    }
    return out;
}

void ParsesKernelDocCmdIntrIn()
{
    const auto bytes = Hex("00000001 00000d05 0001000f 00000001 00000001 00000200 00000040 "
                           "ffffffff 00000000 00000004 00000000 00000000");
    CHECK(bytes.size() == UsbIp::kUrbHeaderSize);
    const auto cmd = UsbIp::ParseCmdSubmit(bytes);
    CHECK(cmd.base.command == UsbIp::Command::CmdSubmit);
    CHECK(cmd.base.seqnum == 0x0d05);
    CHECK(cmd.base.devId == 0x0001000f);
    CHECK(cmd.base.direction == UsbIp::kDirIn);
    CHECK(cmd.base.ep == 1);
    CHECK(cmd.transferFlags == UsbIp::kUrbDirIn);
    CHECK(cmd.transferBufferLength == 0x40);
    CHECK(cmd.startFrame == 0xffffffff);
    CHECK(cmd.numberOfPackets == 0);
    CHECK(!cmd.HasIsoPackets());
    CHECK(cmd.interval == 4);
}

void EncodesKernelDocRetIntrInHeader()
{
    // Echo start_frame / number_of_packets from the command, as the Linux stub does.
    UsbIp::RetSubmit ret;
    ret.seqnum = 0x0d05;
    ret.status = 0;
    ret.actualLength = 0x40;
    ret.startFrame = 0xffffffff;
    ret.numberOfPackets = 0;
    std::vector<uint8_t> data(0x40, 0xAB);
    const auto out = UsbIp::EncodeRetSubmit(ret, data);
    const auto expectHeader = Hex("00000003 00000d05 00000000 00000000 00000000 00000000 "
                                  "00000040 ffffffff 00000000 00000000 00000000 00000000");
    CHECK(out.size() == UsbIp::kUrbHeaderSize + 0x40);
    CHECK(std::equal(expectHeader.begin(), expectHeader.end(), out.begin()));
    CHECK(out[UsbIp::kUrbHeaderSize] == 0xAB);
}

void EncodesRetUnlink()
{
    const auto out = UsbIp::EncodeRetUnlink({7, UsbIp::Errno::kConnReset});
    CHECK(out.size() == UsbIp::kUrbHeaderSize);
    CHECK(out[3] == 4); // RET_UNLINK
    CHECK(out[7] == 7); // seqnum
    // -104 as big-endian two's complement
    CHECK(out[0x14] == 0xFF && out[0x15] == 0xFF && out[0x16] == 0xFF && out[0x17] == 0x98);
}

void ParsesCmdUnlink()
{
    const auto bytes = Hex("00000002 00000006 0001000f 00000000 00000000 00000005 "
                           "00000000 00000000 00000000 00000000 00000000 00000000");
    const auto cmd = UsbIp::ParseCmdUnlink(bytes);
    CHECK(cmd.base.command == UsbIp::Command::CmdUnlink);
    CHECK(cmd.base.seqnum == 6);
    CHECK(cmd.unlinkSeqnum == 5);
}

UsbIp::ExportedDevice SampleDevice()
{
    UsbIp::ExportedDevice d;
    d.path = "/sys/devices/apd/1-1";
    d.busId = "1-1";
    d.busNum = 1;
    d.devNum = 1;
    d.speed = UsbIp::Speed::Full;
    d.idVendor = 0x8087;
    d.idProduct = 0x0033;
    d.bcdDevice = 0x0000;
    d.deviceClass = 0xE0;
    d.deviceSubClass = 0x01;
    d.deviceProtocol = 0x01;
    d.configurationValue = 1;
    d.numConfigurations = 1;
    d.interfaces = {{0xE0, 0x01, 0x01}, {0xE0, 0x01, 0x01}};
    return d;
}

void EncodesDevListLayout()
{
    const auto d = SampleDevice();
    const auto out = UsbIp::EncodeDevListReply({d});
    // 8 header + 4 count + 0x138 record + 4 per interface
    CHECK(out.size() == 0x0C + 0x138 + 2 * 4);
    CHECK(out[0] == 0x01 && out[1] == 0x11); // version 0x0111
    CHECK(out[2] == 0x00 && out[3] == 0x05); // OP_REP_DEVLIST
    CHECK(out[0x0B] == 1);                   // one device
    CHECK(out[0x0C] == '/');
    CHECK(out[0x10C] == '1' && out[0x10D] == '-' && out[0x10E] == '1' && out[0x10F] == 0);
    CHECK(out[0x12F] == 1); // busnum
    CHECK(out[0x133] == 1); // devnum
    CHECK(out[0x137] == 2); // speed full
    CHECK(out[0x138] == 0x80 && out[0x139] == 0x87);
    CHECK(out[0x13A] == 0x00 && out[0x13B] == 0x33);
    CHECK(out[0x13E] == 0xE0);
    CHECK(out[0x141] == 1);                       // bConfigurationValue
    CHECK(out[0x143] == 2);                       // bNumInterfaces
    CHECK(out[0x144] == 0xE0 && out[0x147] == 0); // first interface + padding
    CHECK(d.DevId() == 0x00010001);
}

void EncodesImportLayout()
{
    const auto d = SampleDevice();
    const auto ok = UsbIp::EncodeImportReply(&d);
    CHECK(ok.size() == 0x140);
    CHECK(ok[3] == 0x03 && ok[7] == 0);
    CHECK(ok[0x108] == '1'); // busid
    CHECK(ok[0x13F] == 2);   // bNumInterfaces is the last byte
    const auto fail = UsbIp::EncodeImportReply(nullptr);
    CHECK(fail.size() == UsbIp::kOpHeaderSize);
    CHECK(fail[7] == 1);
}

void ParsesOpRequests()
{
    const auto hdr = Hex("0111 8003 00000000");
    const auto op = UsbIp::ParseOpHeader(hdr);
    CHECK(op.has_value());
    CHECK(op->version == UsbIp::kProtocolVersion);
    CHECK(op->code == static_cast<uint16_t>(UsbIp::OpCode::ReqImport));
    std::vector<uint8_t> busid(32, 0);
    busid[0] = '1';
    busid[1] = '-';
    busid[2] = '1';
    CHECK(UsbIp::ParseBusId(busid) == "1-1");
    std::vector<uint8_t> unterminated(32, 'x');
    CHECK(UsbIp::ParseBusId(unterminated).size() == 32);
    CHECK(!UsbIp::ParseOpHeader(std::vector<uint8_t>(7, 0)).has_value());
}

void ClassifiesSpecialRequests()
{
    using UsbIp::SpecialRequest;
    auto classify = [](std::array<uint8_t, 8> raw) {
        return UsbIp::ClassifySetup(UsbIp::ParseSetup(raw));
    };
    CHECK(
        classify({0x02, 0x01, 0x00, 0x00, 0x81, 0x00, 0x00, 0x00}) ==
        SpecialRequest::ClearEndpointHalt);
    CHECK(
        classify({0x01, 0x0B, 0x02, 0x00, 0x01, 0x00, 0x00, 0x00}) == SpecialRequest::SetInterface);
    CHECK(
        classify({0x00, 0x09, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00}) ==
        SpecialRequest::SetConfiguration);
    CHECK(
        classify({0x23, 0x03, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00}) == SpecialRequest::ResetDevice);
    // GET_DESCRIPTOR(device) and a HID SET_REPORT pass through.
    CHECK(classify({0x80, 0x06, 0x00, 0x01, 0x00, 0x00, 0x12, 0x00}) == SpecialRequest::None);
    CHECK(classify({0x21, 0x09, 0x00, 0x02, 0x00, 0x00, 0x40, 0x00}) == SpecialRequest::None);
    // CLEAR_FEATURE with a non-halt feature is not special.
    CHECK(classify({0x02, 0x01, 0x01, 0x00, 0x81, 0x00, 0x00, 0x00}) == SpecialRequest::None);

    // MediaTek's register accesses go out with recipient device: Linux's (reserved recipient
    // 0x1E) and the Windows driver's (endpoint recipient, register address in wIndex, as
    // traced on the RZ616). Real endpoint requests, other recipients, and standard or class
    // requests are left alone.
    const std::vector<uint8_t> eps{0x81, 0x82, 0x02, 0x83, 0x03, 0x8A, 0x0A}; // RZ616
    auto rewrite = [&eps](uint8_t type, uint16_t index) {
        return UsbIp::VendorRecipientRewrite(type, index, eps);
    };
    CHECK(rewrite(0x5E, 0x0018) == std::optional<uint8_t>{uint8_t{0x40}});
    CHECK(rewrite(0x42, 0x03BC) == std::optional<uint8_t>{uint8_t{0x40}});
    // Reads keep their recipient: the RZ616 tells register reads from WMT event reads by it.
    CHECK(!rewrite(0xDE, 0x0018));
    CHECK(!rewrite(0xC2, 0x2610));
    CHECK(!rewrite(0x42, 0x0082)); // a real endpoint
    CHECK(!rewrite(0xC2, 0x000A));
    CHECK(!rewrite(0xC0, 0x0008));
    CHECK(!rewrite(0x41, 0x03BC));
    CHECK(!rewrite(0x43, 0x0000));
    CHECK(!rewrite(0x22, 0x03BC)); // class, endpoint
    CHECK(!rewrite(0x3E, 0x0000)); // class, reserved recipient
    CHECK(!rewrite(0x1E, 0x0000)); // standard, reserved recipient
    CHECK(!rewrite(0x20, 0x0000)); // HCI command

    // --mediatek: the uhw register read (0x70002610 here, MTK_BT_SUBSYS_RST) is recognized; the
    // WMT event read (0xC0 / 1 / 0x0030), reg_read (0x63) and real endpoints are not.
    auto uhwRead = [&eps](std::array<uint8_t, 8> raw) {
        return UsbIp::IsMediaTekUhwRead(UsbIp::ParseSetup(raw), eps);
    };
    CHECK(uhwRead({0xC2, 0x01, 0x00, 0x70, 0x10, 0x26, 0x04, 0x00}));
    CHECK(uhwRead({0xDE, 0x01, 0x00, 0x70, 0x10, 0x26, 0x04, 0x00}));
    CHECK(!uhwRead({0xC0, 0x01, 0x30, 0x00, 0x00, 0x00, 0x40, 0x00}));
    CHECK(!uhwRead({0xC0, 0x63, 0x01, 0x70, 0x00, 0x02, 0x04, 0x00}));
    CHECK(!uhwRead({0xC2, 0x01, 0x00, 0x70, 0x82, 0x00, 0x04, 0x00})); // endpoint 0x82
    CHECK(!uhwRead({0x42, 0x01, 0x00, 0x70, 0x10, 0x26, 0x04, 0x00})); // OUT
    CHECK(!uhwRead({0xC2, 0x01, 0x00, 0x70, 0x10, 0x26, 0x08, 0x00})); // not 4 bytes

    const auto s = UsbIp::ParseSetup({0xA1, 0x01, 0x34, 0x12, 0x02, 0x00, 0x40, 0x00});
    CHECK(s.IsDeviceToHost());
    CHECK(s.Recipient() == 1);
    CHECK(s.value == 0x1234 && s.index == 2 && s.length == 0x40);
}

// Intel 8087:0033, read 2026-11-30 (AapAccess.md 8.8).
const char *kIntelDevice = "12 01 01 02 E0 01 01 40 87 80 33 00 00 00 00 00 00 01";
const char *kIntelConfig =
    "09 02 C8 00 02 01 00 E0 32"
    "09 04 00 00 03 E0 01 01 00 07 05 81 03 40 00 01 07 05 02 02 40 00 01 07 05 82 02 40 00 01"
    "09 04 01 00 02 E0 01 01 00 07 05 03 01 00 00 01 07 05 83 01 00 00 01"
    "09 04 01 01 02 E0 01 01 00 07 05 03 01 09 00 01 07 05 83 01 09 00 01"
    "09 04 01 02 02 E0 01 01 00 07 05 03 01 11 00 01 07 05 83 01 11 00 01"
    "09 04 01 03 02 E0 01 01 00 07 05 03 01 19 00 01 07 05 83 01 19 00 01"
    "09 04 01 04 02 E0 01 01 00 07 05 03 01 21 00 01 07 05 83 01 21 00 01"
    "09 04 01 05 02 E0 01 01 00 07 05 03 01 31 00 01 07 05 83 01 31 00 01"
    "09 04 01 06 02 E0 01 01 00 07 05 03 01 3F 00 01 07 05 83 01 3F 00 01";

void ParsesIntelRadioDescriptors()
{
    const auto dev = UsbDesc::ParseDeviceDescriptor(Hex(kIntelDevice));
    CHECK(dev.has_value());
    CHECK(dev->idVendor == 0x8087 && dev->idProduct == 0x0033);
    CHECK(dev->bcdUsb == 0x0201 && dev->maxPacketSize0 == 64);
    CHECK(dev->deviceClass == 0xE0);

    const auto bytes = Hex(kIntelConfig);
    CHECK(bytes.size() == 200);
    const auto cfg = UsbDesc::ParseConfiguration(bytes);
    CHECK(cfg.has_value());
    CHECK(cfg->configurationValue == 1);
    CHECK(cfg->interfaces.size() == 2);
    const auto *if0 = UsbDesc::FindInterface(*cfg, 0);
    const auto *if1 = UsbDesc::FindInterface(*cfg, 1);
    CHECK(if0 != nullptr && if1 != nullptr);
    CHECK(if0->altSettings.size() == 1);
    CHECK(if0->altSettings[0].endpoints.size() == 3);
    CHECK(if0->altSettings[0].endpoints[0].address == 0x81);
    CHECK(if0->altSettings[0].endpoints[0].type == UsbDesc::TransferType::Interrupt);
    CHECK(if0->altSettings[0].endpoints[1].type == UsbDesc::TransferType::Bulk);
    CHECK(if1->altSettings.size() == 7);
    const auto *alt6 = UsbDesc::FindAltSetting(*if1, 6);
    CHECK(alt6 != nullptr);
    CHECK(alt6->endpoints[1].address == 0x83);
    CHECK(alt6->endpoints[1].type == UsbDesc::TransferType::Isochronous);
    CHECK(alt6->endpoints[1].maxPacketSize == 63);
}

void ParsesMysticLightDescriptors()
{
    const auto cfg = UsbDesc::ParseConfiguration(
        Hex("09 02 29 00 01 01 00 80 FA 09 04 00 00 02 03 00 00 00 09 21 10 01 00 01 22 FE 00 "
            "07 05 81 03 40 00 05 07 05 02 03 40 00 05"));
    CHECK(cfg.has_value());
    CHECK(cfg->interfaces.size() == 1);
    const auto &alt = cfg->interfaces[0].altSettings[0];
    CHECK(alt.interfaceClass == 0x03);
    CHECK(alt.endpoints.size() == 2); // HID class descriptor skipped
    CHECK(alt.endpoints[1].address == 0x02);
    CHECK(!alt.endpoints[1].IsIn());
}

void EncodesIsoFailureWithDescriptors()
{
    // Two requested packets: offset/length/actual/status, big-endian.
    const auto requested =
        UsbIp::ParseIsoDescriptors(Hex("00000000 0000003F 00000000 00000000"
                                       "0000003F 0000003F 00000000 00000000"
                                       "AABB")); // trailing partial entry ignored
    CHECK(requested.size() == 2);
    CHECK(requested[1].offset == 0x3F);
    CHECK(requested[1].length == 0x3F);

    const auto out = UsbIp::EncodeIsoFailure(0x1234, UsbIp::Errno::kNoSys, 0x10, requested);
    CHECK(out.size() == UsbIp::kUrbHeaderSize + 2 * UsbIp::kIsoDescriptorSize);
    const auto expectHeader =
        Hex("00000003 00001234 00000000 00000000 00000000" // RET_SUBMIT, seqnum, devid/dir/ep 0
            "FFFFFFDA 00000000 00000010 00000002 00000002" // -ENOSYS, actual 0, start, n, errors
            "0000000000000000");
    CHECK(std::equal(expectHeader.begin(), expectHeader.end(), out.begin()));
    const auto expectIso = Hex("00000000 0000003F 00000000 FFFFFFDA"
                               "0000003F 0000003F 00000000 FFFFFFDA");
    CHECK(std::equal(expectIso.begin(), expectIso.end(), out.begin() + UsbIp::kUrbHeaderSize));
}

void PacksIsoInCompletion()
{
    // Three 4-byte packets requested; the controller delivered 3, 0 and 4 (clamped from 9) bytes.
    const std::vector<UsbIp::IsoPacketDescriptor> req{{0, 4, 0, 0}, {4, 4, 0, 0}, {8, 4, 0, 0}};
    const std::vector<UsbIp::IsoPacketResult> res{{0, 3, 0}, {4, 0, -18}, {8, 9, 0}};
    const auto buffer = Hex("A1A2A3FF B1B2B3B4 C1C2C3C4");
    const auto out = UsbIp::EncodeIsoInCompletion(7, 0x20, req, res, buffer);

    const auto expectHeader = Hex(
        "00000003 00000007 00000000 00000000 00000000"
        "00000000 00000007 00000020 00000003 00000001" // status 0, actual 7, start, n 3, 1 error
        "0000000000000000");
    CHECK(out.size() == UsbIp::kUrbHeaderSize + 7 + 3 * UsbIp::kIsoDescriptorSize);
    CHECK(std::equal(expectHeader.begin(), expectHeader.end(), out.begin()));
    const auto expectData = Hex("A1A2A3 C1C2C3C4"); // back to back, no gap for the empty packet
    CHECK(std::equal(expectData.begin(), expectData.end(), out.begin() + UsbIp::kUrbHeaderSize));
    const auto expectIso = Hex("00000000 00000004 00000003 00000000"
                               "00000004 00000004 00000000 FFFFFFEE"
                               "00000008 00000004 00000004 00000000");
    CHECK(std::equal(expectIso.begin(), expectIso.end(), out.begin() + UsbIp::kUrbHeaderSize + 7));

    // Missing results and offsets past the buffer never read out of bounds.
    const std::vector<UsbIp::IsoPacketResult> shortRes{{100, 4, 0}};
    const auto out2 = UsbIp::EncodeIsoInCompletion(8, 0, req, shortRes, buffer);
    CHECK(out2.size() == UsbIp::kUrbHeaderSize + 3 * UsbIp::kIsoDescriptorSize);
    CHECK(out2[0x1B] == 0); // actual_length 0
    CHECK(out2[0x27] == 2); // error_count 2 (the two missing results)
}

void EncodesIsoOutCompletion()
{
    const std::vector<UsbIp::IsoPacketDescriptor> req{{0, 63, 0, 0}};
    const auto out = UsbIp::EncodeIsoOutCompletion(9, 0, req);
    CHECK(out.size() == UsbIp::kUrbHeaderSize + UsbIp::kIsoDescriptorSize);
    CHECK(out[0x1B] == 63); // actual_length
    CHECK(out[0x23] == 1);  // number_of_packets
    const auto expectIso = Hex("00000000 0000003F 0000003F 00000000");
    CHECK(std::equal(expectIso.begin(), expectIso.end(), out.begin() + UsbIp::kUrbHeaderSize));
}

void RejectsMalformedConfiguration()
{
    // wTotalLength claims more than we have.
    CHECK(!UsbDesc::ParseConfiguration(Hex("09 02 20 00 01 01 00 80 FA")).has_value());
    // A descriptor whose bLength runs past the end.
    CHECK(!UsbDesc::ParseConfiguration(Hex("09 02 0C 00 01 01 00 80 FA 09 04 00")).has_value());
    // Zero bLength would loop forever.
    CHECK(!UsbDesc::ParseConfiguration(Hex("09 02 0B 00 01 01 00 80 FA 00 04")).has_value());
    // Endpoint before any interface.
    CHECK(!UsbDesc::ParseConfiguration(Hex("09 02 10 00 01 01 00 80 FA 07 05 81 03 40 00 05"))
               .has_value());
}

} // namespace

int main()
{
    ParsesKernelDocCmdIntrIn();
    EncodesKernelDocRetIntrInHeader();
    EncodesRetUnlink();
    ParsesCmdUnlink();
    EncodesDevListLayout();
    EncodesImportLayout();
    ParsesOpRequests();
    ClassifiesSpecialRequests();
    ParsesIntelRadioDescriptors();
    ParsesMysticLightDescriptors();
    RejectsMalformedConfiguration();
    EncodesIsoFailureWithDescriptors();
    PacksIsoInCompletion();
    EncodesIsoOutCompletion();

    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("All UsbIpProtocol tests passed");
    return EXIT_SUCCESS;
}

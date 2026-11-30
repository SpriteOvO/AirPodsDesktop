#include "HciTrace.h"

#include <format>
#include <string_view>

namespace Hci {

namespace {

struct Named {
    uint16_t code;
    const char *name;
};

// Commands seen on Windows' BTHUSB plus the ones whose presence answers the open questions in
// 8.15 (page scan, connection setup). Anything else is logged by opcode only.
constexpr Named kCommands[] = {
    {0x0401, "Inquiry"},
    {0x0402, "Inquiry_Cancel"},
    {0x0405, "Create_Connection"},
    {0x0406, "Disconnect"},
    {0x0408, "Create_Connection_Cancel"},
    {0x0409, "Accept_Connection_Request"},
    {0x040A, "Reject_Connection_Request"},
    {0x040B, "Link_Key_Request_Reply"},
    {0x040C, "Link_Key_Request_Negative_Reply"},
    {0x040D, "PIN_Code_Request_Reply"},
    {0x0411, "Authentication_Requested"},
    {0x0413, "Set_Connection_Encryption"},
    {0x0419, "Remote_Name_Request"},
    {0x041A, "Remote_Name_Request_Cancel"},
    {0x041B, "Read_Remote_Supported_Features"},
    {0x041C, "Read_Remote_Extended_Features"},
    {0x041D, "Read_Remote_Version_Information"},
    {0x0428, "Setup_Synchronous_Connection"},
    {0x0429, "Accept_Synchronous_Connection_Request"},
    {0x042B, "IO_Capability_Request_Reply"},
    {0x042C, "User_Confirmation_Request_Reply"},
    {0x043D, "Enhanced_Setup_Synchronous_Connection"},
    {0x043E, "Enhanced_Accept_Synchronous_Connection_Request"},
    {0x0803, "Sniff_Mode"},
    {0x0804, "Exit_Sniff_Mode"},
    {0x0809, "Role_Discovery"},
    {0x080B, "Switch_Role"},
    {0x080D, "Write_Link_Policy_Settings"},
    {0x080F, "Write_Default_Link_Policy_Settings"},
    {0x0811, "Sniff_Subrating"},
    {0x0C01, "Set_Event_Mask"},
    {0x0C03, "Reset"},
    {0x0C05, "Set_Event_Filter"},
    {0x0C13, "Write_Local_Name"},
    {0x0C14, "Read_Local_Name"},
    {0x0C18, "Write_Page_Timeout"},
    {0x0C19, "Read_Scan_Enable"},
    {0x0C1A, "Write_Scan_Enable"},
    {0x0C1B, "Read_Page_Scan_Activity"},
    {0x0C1C, "Write_Page_Scan_Activity"},
    {0x0C1E, "Write_Inquiry_Scan_Activity"},
    {0x0C20, "Write_Authentication_Enable"},
    {0x0C23, "Read_Class_Of_Device"},
    {0x0C24, "Write_Class_Of_Device"},
    {0x0C33, "Host_Buffer_Size"},
    {0x0C35, "Host_Number_Of_Completed_Packets"},
    {0x0C43, "Write_Inquiry_Scan_Type"},
    {0x0C45, "Write_Inquiry_Mode"},
    {0x0C47, "Write_Page_Scan_Type"},
    {0x0C52, "Write_Extended_Inquiry_Response"},
    {0x0C56, "Write_Simple_Pairing_Mode"},
    {0x0C63, "Set_Event_Mask_Page_2"},
    {0x0C6D, "Write_LE_Host_Support"},
    {0x0C7A, "Write_Secure_Connections_Host_Support"},
    {0x1001, "Read_Local_Version_Information"},
    {0x1002, "Read_Local_Supported_Commands"},
    {0x1003, "Read_Local_Supported_Features"},
    {0x1004, "Read_Local_Extended_Features"},
    {0x1005, "Read_Buffer_Size"},
    {0x1009, "Read_BD_ADDR"},
    {0x1405, "Read_RSSI"},
    {0x2001, "LE_Set_Event_Mask"},
    {0x2002, "LE_Read_Buffer_Size"},
    {0x2005, "LE_Set_Random_Address"},
    {0x2006, "LE_Set_Advertising_Parameters"},
    {0x2008, "LE_Set_Advertising_Data"},
    {0x200A, "LE_Set_Advertising_Enable"},
    {0x200B, "LE_Set_Scan_Parameters"},
    {0x200C, "LE_Set_Scan_Enable"},
    {0x200D, "LE_Create_Connection"},
    {0x200E, "LE_Create_Connection_Cancel"},
    {0x2011, "LE_Add_Device_To_Filter_Accept_List"},
    {0x2013, "LE_Connection_Update"},
    {0x2016, "LE_Read_Remote_Features"},
    {0x2019, "LE_Enable_Encryption"},
    {0x201A, "LE_Long_Term_Key_Request_Reply"},
    {0x2027, "LE_Add_Device_To_Resolving_List"},
    {0x202D, "LE_Set_Address_Resolution_Enable"},
    {0x2041, "LE_Set_Extended_Scan_Parameters"},
    {0x2042, "LE_Set_Extended_Scan_Enable"},
    {0x2043, "LE_Extended_Create_Connection"},
};

constexpr Named kEvents[] = {
    {0x01, "Inquiry_Complete"},
    {0x02, "Inquiry_Result"},
    {0x03, "Connection_Complete"},
    {0x04, "Connection_Request"},
    {0x05, "Disconnection_Complete"},
    {0x06, "Authentication_Complete"},
    {0x07, "Remote_Name_Request_Complete"},
    {0x08, "Encryption_Change"},
    {0x0B, "Read_Remote_Supported_Features_Complete"},
    {0x0C, "Read_Remote_Version_Information_Complete"},
    {0x0E, "Command_Complete"},
    {0x0F, "Command_Status"},
    {0x10, "Hardware_Error"},
    {0x12, "Role_Change"},
    {0x13, "Number_Of_Completed_Packets"},
    {0x14, "Mode_Change"},
    {0x16, "PIN_Code_Request"},
    {0x17, "Link_Key_Request"},
    {0x18, "Link_Key_Notification"},
    {0x1B, "Max_Slots_Change"},
    {0x20, "Page_Scan_Repetition_Mode_Change"},
    {0x22, "Inquiry_Result_with_RSSI"},
    {0x23, "Read_Remote_Extended_Features_Complete"},
    {0x2C, "Synchronous_Connection_Complete"},
    {0x2F, "Extended_Inquiry_Result"},
    {0x30, "Encryption_Key_Refresh_Complete"},
    {0x31, "IO_Capability_Request"},
    {0x32, "IO_Capability_Response"},
    {0x33, "User_Confirmation_Request"},
    {0x36, "Simple_Pairing_Complete"},
    {0x3E, "LE_Meta"},
    {0xFF, "Vendor"},
};

constexpr Named kLeSubevents[] = {
    {0x01, "LE_Connection_Complete"},         {0x02, "LE_Advertising_Report"},
    {0x03, "LE_Connection_Update_Complete"},  {0x04, "LE_Read_Remote_Features_Complete"},
    {0x05, "LE_Long_Term_Key_Request"},       {0x0A, "LE_Enhanced_Connection_Complete"},
    {0x0C, "LE_PHY_Update_Complete"},         {0x0D, "LE_Extended_Advertising_Report"},
    {0x14, "LE_Channel_Selection_Algorithm"},
};

template <size_t N>
const char *Find(const Named (&table)[N], uint16_t code)
{
    for (const auto &e : table) {
        if (e.code == code) {
            return e.name;
        }
    }
    return nullptr;
}

uint16_t U16(std::span<const uint8_t> p, size_t at)
{
    return static_cast<uint16_t>(p[at] | (p[at + 1] << 8));
}

// Connection handles are the low 12 bits; the top bits are packet-boundary flags.
uint16_t Handle(std::span<const uint8_t> p, size_t at)
{
    return static_cast<uint16_t>(U16(p, at) & 0x0FFF);
}

const char *ScanEnableName(uint8_t v)
{
    switch (v) {
    case 0x00:
        return "none";
    case 0x01:
        return "inquiry";
    case 0x02:
        return "page";
    case 0x03:
        return "inquiry+page";
    default:
        return "?";
    }
}

const char *LinkTypeName(uint8_t v)
{
    switch (v) {
    case 0x00:
        return "SCO";
    case 0x01:
        return "ACL";
    case 0x02:
        return "eSCO";
    default:
        return "?";
    }
}

std::string SubeventName(uint8_t code)
{
    if (const char *n = Find(kLeSubevents, code)) {
        return n;
    }
    return std::format("LE_Subevent_0x{:02X}", code);
}

// Parameters of commands that are safe to show. Everything else gets the name and length only.
std::string CommandDetail(uint16_t opcode, std::span<const uint8_t> params)
{
    switch (opcode) {
    case 0x0C1A: // Write_Scan_Enable: Scan_Enable
        if (params.size() >= 1) {
            return std::format(" scan={}", ScanEnableName(params[0]));
        }
        break;
    case 0x0C1C: // Write_Page_Scan_Activity: interval, window (0.625 ms slots)
        if (params.size() >= 4) {
            return std::format(" interval={} window={}", U16(params, 0), U16(params, 2));
        }
        break;
    case 0x0C18: // Write_Page_Timeout (slots)
        if (params.size() >= 2) {
            return std::format(" timeout={}", U16(params, 0));
        }
        break;
    case 0x0409: // Accept_Connection_Request: BD_ADDR (6), Role (1). The address is skipped.
        if (params.size() >= 7) {
            return std::format(" role={}", params[6] == 0 ? "central" : "peripheral");
        }
        break;
    case 0x040A: // Reject_Connection_Request: BD_ADDR (6), Reason (1)
        if (params.size() >= 7) {
            return std::format(" reason=0x{:02X}", params[6]);
        }
        break;
    case 0x0406: // Disconnect: handle, reason
        if (params.size() >= 3) {
            return std::format(" handle={} reason=0x{:02X}", Handle(params, 0), params[2]);
        }
        break;
    case 0x200C: // LE_Set_Scan_Enable: enable, filter duplicates
    case 0x2042: // LE_Set_Extended_Scan_Enable: enable, filter duplicates, duration, period
        if (params.size() >= 1) {
            return std::format(" enable={}", params[0]);
        }
        break;
    default:
        break;
    }
    return {};
}

std::string StatusText(uint8_t status)
{
    return status == 0 ? std::string("ok") : std::format("0x{:02X}", status);
}

// Command_Complete return parameters that are safe to show: the status (first byte for every
// command that has one), plus the value of the reads this trace is about.
std::string CommandCompleteDetail(uint16_t opcode, std::span<const uint8_t> ret)
{
    if (opcode == 0x0000 || ret.empty()) {
        return {};
    }
    std::string out = std::format(" status={}", StatusText(ret[0]));
    if (opcode == 0x0C19 && ret.size() >= 2) { // Read_Scan_Enable
        out += std::format(" scan={}", ScanEnableName(ret[1]));
    }
    else if (opcode == 0x0C1B && ret.size() >= 5) { // Read_Page_Scan_Activity
        out += std::format(" interval={} window={}", U16(ret, 1), U16(ret, 3));
    }
    return out;
}

} // namespace

std::optional<uint8_t> ResetCompleteStatus(std::span<const uint8_t> event)
{
    // Command_Complete: code 0x0E, plen, Num_HCI_Command_Packets, opcode 0x0C03 (LE), status.
    if (event.size() >= 6 && event[0] == 0x0E && event[1] >= 4 && event[3] == 0x03 &&
        event[4] == 0x0C)
    {
        return event[5];
    }
    return std::nullopt;
}

std::string CommandName(uint16_t opcode)
{
    if (const char *n = Find(kCommands, opcode)) {
        return n;
    }
    if ((opcode >> 10) == 0x3F) {
        return std::format("Vendor_0x{:03X}", opcode & 0x3FF);
    }
    return std::format("Opcode_0x{:04X}", opcode);
}

std::string EventName(uint8_t code)
{
    if (const char *n = Find(kEvents, code)) {
        return n;
    }
    return std::format("Event_0x{:02X}", code);
}

Described DescribeCommand(std::span<const uint8_t> packet)
{
    if (packet.size() < 3) {
        return {std::format("HCI cmd (short, {} bytes)", packet.size()), {}};
    }
    const uint16_t opcode = U16(packet, 0);
    const size_t plen = packet[2];
    const auto params = packet.subspan(3);
    std::string text = std::format("HCI cmd {}", CommandName(opcode));
    if (params.size() != plen) {
        text += std::format(" (plen {} but {} bytes)", plen, params.size());
        return {text, {}};
    }
    text += CommandDetail(opcode, params);
    if (opcode == 0x0C35) {
        return {text, "Host_Number_Of_Completed_Packets"};
    }
    return {text, {}};
}

Described DescribeEvent(std::span<const uint8_t> packet)
{
    if (packet.size() < 2) {
        return {std::format("HCI evt (short, {} bytes)", packet.size()), {}};
    }
    const uint8_t code = packet[0];
    const size_t plen = packet[1];
    const auto p = packet.subspan(2);
    if (p.size() != plen) {
        // A transfer that is not exactly one event (split or merged); name what it starts with.
        return {
            std::format(
                "HCI evt {} (plen {} but {} bytes; not one whole event)", EventName(code), plen,
                p.size()),
            {}};
    }

    std::string name = EventName(code);
    std::string detail;
    std::string noisy;
    switch (code) {
    case 0x0E: // Command_Complete: Num_HCI_Command_Packets, opcode, return parameters
        if (p.size() >= 3) {
            const uint16_t opcode = U16(p, 1);
            detail = std::format(" {}", CommandName(opcode)) +
                     CommandCompleteDetail(opcode, p.subspan(3));
            if (opcode == 0x0C35) {
                noisy = "Command_Complete(Host_Number_Of_Completed_Packets)";
            }
        }
        break;
    case 0x0F: // Command_Status: status, Num_HCI_Command_Packets, opcode
        if (p.size() >= 4) {
            detail = std::format(" {} status={}", CommandName(U16(p, 2)), StatusText(p[0]));
        }
        break;
    case 0x03: // Connection_Complete: status, handle, BD_ADDR (6), link type, encryption
        if (p.size() >= 11) {
            detail = std::format(
                " status={} handle={} link={} encryption={}", StatusText(p[0]), Handle(p, 1),
                LinkTypeName(p[9]), p[10]);
        }
        break;
    case 0x04: // Connection_Request: BD_ADDR (6), class of device (3), link type
        if (p.size() >= 10) {
            detail = std::format(" link={}", LinkTypeName(p[9]));
        }
        break;
    case 0x05: // Disconnection_Complete: status, handle, reason
        if (p.size() >= 4) {
            detail = std::format(
                " status={} handle={} reason=0x{:02X}", StatusText(p[0]), Handle(p, 1), p[3]);
        }
        break;
    case 0x06: // Authentication_Complete: status, handle
    case 0x30: // Encryption_Key_Refresh_Complete: status, handle
        if (p.size() >= 3) {
            detail = std::format(" status={} handle={}", StatusText(p[0]), Handle(p, 1));
        }
        break;
    case 0x08: // Encryption_Change: status, handle, enabled
        if (p.size() >= 4) {
            detail = std::format(
                " status={} handle={} enabled={}", StatusText(p[0]), Handle(p, 1), p[3]);
        }
        break;
    case 0x12: // Role_Change: status, BD_ADDR (6), new role
        if (p.size() >= 8) {
            detail = std::format(
                " status={} role={}", StatusText(p[0]), p[7] == 0 ? "central" : "peripheral");
        }
        break;
    case 0x14: // Mode_Change: status, handle, mode, interval
        if (p.size() >= 6) {
            static constexpr const char *kModes[] = {"active", "hold", "sniff"};
            detail = std::format(
                " status={} handle={} mode={} interval={}", StatusText(p[0]), Handle(p, 1),
                p[3] < 3 ? kModes[p[3]] : "?", U16(p, 4));
        }
        break;
    case 0x2C: // Synchronous_Connection_Complete: status, handle, BD_ADDR (6), link type, ...
        if (p.size() >= 10) {
            detail = std::format(
                " status={} handle={} link={}", StatusText(p[0]), Handle(p, 1), LinkTypeName(p[9]));
        }
        break;
    case 0x10: // Hardware_Error: code
        if (p.size() >= 1) {
            detail = std::format(" code=0x{:02X}", p[0]);
        }
        break;
    case 0x13:
        noisy = name;
        break;
    case 0x02:
    case 0x22:
    case 0x2F:
        noisy = name;
        break;
    case 0x3E: // LE_Meta: subevent, ...
        if (p.size() >= 1) {
            const uint8_t sub = p[0];
            name = SubeventName(sub);
            if (sub == 0x02 || sub == 0x0D) {
                noisy = name;
            }
            else if ((sub == 0x01 || sub == 0x0A) && p.size() >= 5) {
                // status, handle, role
                detail = std::format(
                    " status={} handle={} role={}", StatusText(p[1]), Handle(p, 2),
                    p[4] == 0 ? "central" : "peripheral");
            }
            else if (sub == 0x03 && p.size() >= 4) {
                detail = std::format(" status={} handle={}", StatusText(p[1]), Handle(p, 2));
            }
        }
        break;
    default:
        // Named only: this includes Link_Key_Notification, IO capability and pairing events.
        break;
    }
    return {std::format("HCI evt {}{}", name, detail), noisy};
}

std::vector<std::string> Tracer::Feed(const Described &d, int64_t nowMs)
{
    if (_lastSummaryMs < 0) {
        _lastSummaryMs = nowMs;
    }
    std::vector<std::string> lines;
    if (!d.noisyKey.empty()) {
        ++_counts[d.noisyKey];
        if (nowMs - _lastSummaryMs >= _intervalMs) {
            if (auto s = TakeSummary(nowMs)) {
                lines.push_back(std::move(*s));
            }
        }
        return lines;
    }
    if (auto s = TakeSummary(nowMs)) {
        lines.push_back(std::move(*s));
    }
    lines.push_back(d.text);
    return lines;
}

std::optional<std::string> Tracer::TakeSummary(int64_t nowMs)
{
    _lastSummaryMs = nowMs;
    if (_counts.empty()) {
        return std::nullopt;
    }
    std::string out = "HCI (counted)";
    for (const auto &[key, count] : _counts) {
        out += std::format(" {}x{}", key, count);
    }
    _counts.clear();
    return out;
}

} // namespace Hci

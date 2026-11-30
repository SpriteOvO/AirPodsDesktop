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
    // Added for I7 (buffer sizes, flow control, flushing) and the unnamed opcodes seen in I5/I6.
    {0x041F, "Read_Clock_Offset"},
    {0x0807, "QoS_Setup"},
    {0x0C08, "Flush"},
    {0x0C27, "Read_Automatic_Flush_Timeout"},
    {0x0C28, "Write_Automatic_Flush_Timeout"},
    {0x0C2D, "Read_Transmit_Power_Level"},
    {0x0C31, "Set_Controller_To_Host_Flow_Control"},
    {0x0C36, "Read_Link_Supervision_Timeout"},
    {0x0C37, "Write_Link_Supervision_Timeout"},
    {0x0C5F, "Enhanced_Flush"},
    {0x1403, "Read_Link_Quality"},
    {0x2003, "LE_Read_Local_Supported_Features"},
    {0x201C, "LE_Read_Supported_States"},
    {0x2060, "LE_Read_Buffer_Size_v2"},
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
    {0x0D, "QoS_Setup_Complete"},
    {0x11, "Flush_Occurred"},
    {0x1A, "Data_Buffer_Overflow"},
    {0x1C, "Read_Clock_Offset_Complete"},
};

constexpr Named kLeSubevents[] = {
    {0x01, "LE_Connection_Complete"},         {0x02, "LE_Advertising_Report"},
    {0x03, "LE_Connection_Update_Complete"},  {0x04, "LE_Read_Remote_Features_Complete"},
    {0x05, "LE_Long_Term_Key_Request"},       {0x0A, "LE_Enhanced_Connection_Complete"},
    {0x0C, "LE_PHY_Update_Complete"},         {0x0D, "LE_Extended_Advertising_Report"},
    {0x14, "LE_Channel_Selection_Algorithm"}, {0x07, "LE_Data_Length_Change"},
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
    case 0x0C33: // Host_Buffer_Size: ACL length (2), SCO length (1), ACL count (2), SCO count (2)
        if (params.size() >= 7) {
            return std::format(
                " acl_len={} sco_len={} acl_num={} sco_num={}", U16(params, 0), params[2],
                U16(params, 3), U16(params, 5));
        }
        break;
    case 0x0C31: // Set_Controller_To_Host_Flow_Control: 0 off, 1 ACL, 2 SCO, 3 both
        if (params.size() >= 1) {
            return std::format(" enable={}", params[0]);
        }
        break;
    case 0x0C08: // Flush: handle
    case 0x0C5F: // Enhanced_Flush: handle, packet type
        if (params.size() >= 2) {
            return std::format(" handle={}", Handle(params, 0));
        }
        break;
    case 0x0C28: // Write_Automatic_Flush_Timeout: handle, timeout (0.625 ms; 0 = infinite)
        if (params.size() >= 4) {
            return std::format(" handle={} timeout={}", Handle(params, 0), U16(params, 2));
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
    else if (opcode == 0x1005 && ret.size() >= 8) { // Read_Buffer_Size
        out += std::format(
            " acl_len={} sco_len={} acl_num={} sco_num={}", U16(ret, 1), ret[3], U16(ret, 4),
            U16(ret, 6));
    }
    else if ((opcode == 0x2002 || opcode == 0x2060) && ret.size() >= 4) { // LE_Read_Buffer_Size
        out += std::format(" le_acl_len={} le_acl_num={}", U16(ret, 1), ret[3]);
    }
    else if (opcode == 0x0C27 && ret.size() >= 5) { // Read_Automatic_Flush_Timeout
        out += std::format(" handle={} timeout={}", Handle(ret, 1), U16(ret, 3));
    }
    return out;
}

} // namespace

std::optional<uint8_t> CommandCompleteStatus(std::span<const uint8_t> event, uint16_t opcode)
{
    // Command_Complete: code 0x0E, plen, Num_HCI_Command_Packets, opcode (LE), status.
    if (event.size() >= 6 && event[0] == 0x0E && event[1] >= 4 && U16(event, 3) == opcode) {
        return event[5];
    }
    return std::nullopt;
}

std::optional<uint8_t> ResetCompleteStatus(std::span<const uint8_t> event)
{
    return CommandCompleteStatus(event, 0x0C03);
}

namespace {

constexpr Named kSignaling[] = {
    {0x01, "Command_Reject"},
    {0x02, "Connection_Request"},
    {0x03, "Connection_Response"},
    {0x04, "Configuration_Request"},
    {0x05, "Configuration_Response"},
    {0x06, "Disconnection_Request"},
    {0x07, "Disconnection_Response"},
    {0x08, "Echo_Request"},
    {0x09, "Echo_Response"},
    {0x0A, "Information_Request"},
    {0x0B, "Information_Response"},
    {0x12, "Connection_Parameter_Update_Request"},
    {0x13, "Connection_Parameter_Update_Response"},
    {0x14, "LE_Credit_Based_Connection_Request"},
    {0x15, "LE_Credit_Based_Connection_Response"},
    {0x16, "Flow_Control_Credit_Ind"},
    {0x17, "Credit_Based_Connection_Request"},
    {0x18, "Credit_Based_Connection_Response"},
};

// The allowlisted fields of one signaling command (Core Vol 3, Part A, section 4).
std::string SignalingDetail(uint8_t code, std::span<const uint8_t> d)
{
    const auto cid = [&](size_t at) { return std::format("0x{:04X}", U16(d, at)); };
    switch (code) {
    case 0x01: // Command_Reject: reason
        if (d.size() >= 2) {
            return std::format(" reason={}", U16(d, 0));
        }
        break;
    case 0x02: // Connection_Request: PSM, SCID
        if (d.size() >= 4) {
            return std::format(" psm=0x{:04X} scid={}", U16(d, 0), cid(2));
        }
        break;
    case 0x03: // Connection_Response: DCID, SCID, result, status
        if (d.size() >= 8) {
            return std::format(
                " dcid={} scid={} result={} status={}", cid(0), cid(2), U16(d, 4), U16(d, 6));
        }
        break;
    case 0x04: // Configuration_Request: DCID, flags, options (not decoded)
        if (d.size() >= 4) {
            return std::format(" dcid={} flags={}", cid(0), U16(d, 2));
        }
        break;
    case 0x05: // Configuration_Response: SCID, flags, result, options (not decoded)
        if (d.size() >= 6) {
            return std::format(" scid={} flags={} result={}", cid(0), U16(d, 2), U16(d, 4));
        }
        break;
    case 0x06: // Disconnection_Request: DCID, SCID
    case 0x07: // Disconnection_Response: DCID, SCID
        if (d.size() >= 4) {
            return std::format(" dcid={} scid={}", cid(0), cid(2));
        }
        break;
    case 0x0A: // Information_Request: info type
        if (d.size() >= 2) {
            return std::format(" type={}", U16(d, 0));
        }
        break;
    case 0x0B: // Information_Response: info type, result, data (not decoded)
        if (d.size() >= 4) {
            return std::format(" type={} result={}", U16(d, 0), U16(d, 2));
        }
        break;
    case 0x13: // Connection_Parameter_Update_Response: result
        if (d.size() >= 2) {
            return std::format(" result={}", U16(d, 0));
        }
        break;
    case 0x14: // LE_Credit_Based_Connection_Request: LE_PSM, SCID, MTU, MPS, credits
        if (d.size() >= 10) {
            return std::format(
                " psm=0x{:04X} scid={} mtu={} mps={} credits={}", U16(d, 0), cid(2), U16(d, 4),
                U16(d, 6), U16(d, 8));
        }
        break;
    case 0x15: // LE_Credit_Based_Connection_Response: DCID, MTU, MPS, credits, result
        if (d.size() >= 10) {
            return std::format(
                " dcid={} mtu={} mps={} credits={} result={}", cid(0), U16(d, 2), U16(d, 4),
                U16(d, 6), U16(d, 8));
        }
        break;
    case 0x16: // Flow_Control_Credit_Ind: CID, credits
        if (d.size() >= 4) {
            return std::format(" cid={} credits={}", cid(0), U16(d, 2));
        }
        break;
    case 0x17: // Credit_Based_Connection_Request: SPSM, MTU, MPS, credits, SCIDs (count only)
        if (d.size() >= 8) {
            return std::format(" psm=0x{:04X} channels={}", U16(d, 0), (d.size() - 8) / 2);
        }
        break;
    case 0x18: // Credit_Based_Connection_Response: MTU, MPS, credits, result, DCIDs
        if (d.size() >= 8) {
            return std::format(" result={}", U16(d, 6));
        }
        break;
    default:
        break;
    }
    return {};
}

std::string FixedChannelName(uint16_t cid)
{
    switch (cid) {
    case 0x0002:
        return "connectionless";
    case 0x0004:
        return "ATT";
    case 0x0006:
    case 0x0007:
        return "SMP";
    default:
        return cid >= 0x0040 ? "dynamic" : std::format("fixed 0x{:04X}", cid);
    }
}

} // namespace

std::optional<HandleChange> AclHandleChange(std::span<const uint8_t> event)
{
    if (event.size() < 2 || static_cast<size_t>(event[1]) != event.size() - 2) {
        return std::nullopt;
    }
    const auto p = event.subspan(2);
    switch (event[0]) {
    case 0x03: // Connection_Complete: status, handle, BD_ADDR, link type, ...
        if (p.size() >= 10 && p[0] == 0 && p[9] == 0x01) {
            return HandleChange{true, Handle(p, 1)};
        }
        break;
    case 0x05: // Disconnection_Complete: status, handle, reason
        if (p.size() >= 3 && p[0] == 0) {
            return HandleChange{false, Handle(p, 1)};
        }
        break;
    case 0x3E: // LE_(Enhanced_)Connection_Complete: subevent, status, handle, ...
        if (p.size() >= 4 && (p[0] == 0x01 || p[0] == 0x0A) && p[1] == 0) {
            return HandleChange{true, Handle(p, 2)};
        }
        break;
    default:
        break;
    }
    return std::nullopt;
}

std::optional<uint16_t> FirstAclHandle(std::span<const uint8_t> transfer)
{
    if (transfer.size() < 4) {
        return std::nullopt;
    }
    return Handle(transfer, 0);
}

std::vector<Described> DescribeAcl(std::span<const uint8_t> transfer, bool fromHost)
{
    const char *dir = fromHost ? "tx" : "rx";
    std::vector<Described> out;
    size_t at = 0;
    while (at + 4 <= transfer.size()) {
        const uint16_t head = U16(transfer, at);
        const uint16_t handle = head & 0x0FFF;
        const uint8_t pb = (head >> 12) & 0x03;
        const size_t length = U16(transfer, at + 2);
        if (at + 4 + length > transfer.size()) {
            out.push_back({std::format("ACL {} (truncated packet)", dir), {}});
            break;
        }
        const auto data = transfer.subspan(at + 4, length);
        at += 4 + length;

        // PB 0b01 is a continuation fragment: its bytes belong to the PDU before it.
        if (pb == 0x01 || data.size() < 4) {
            out.push_back({{}, std::format("ACL {} continuation", dir)});
            continue;
        }
        const size_t l2len = U16(data, 0);
        const uint16_t cid = U16(data, 2);
        if (cid != 0x0001 && cid != 0x0005) {
            out.push_back({{}, std::format("ACL {} {}", dir, FixedChannelName(cid))});
            continue;
        }
        if (l2len > data.size() - 4) {
            out.push_back(
                {std::format(
                     "L2CAP {} h={} signaling split over fragments (not decoded)", dir, handle),
                 {}});
            continue;
        }
        // BR/EDR may pack several commands into one signaling frame; LE carries one.
        auto cmds = data.subspan(4, l2len);
        while (cmds.size() >= 4) {
            const uint8_t code = cmds[0];
            const uint8_t id = cmds[1];
            const size_t clen = U16(cmds, 2);
            if (clen > cmds.size() - 4) {
                out.push_back({std::format("L2CAP {} h={} malformed command", dir, handle), {}});
                break;
            }
            const auto body = cmds.subspan(4, clen);
            const char *name = Find(kSignaling, code);
            out.push_back(
                {std::format(
                     "L2CAP {} h={} {} id={}{}", dir, handle,
                     name ? std::string(name) : std::format("Signal_0x{:02X}", code), id,
                     SignalingDetail(code, body)),
                 {}});
            cmds = cmds.subspan(4 + clen);
            if (cid == 0x0005) {
                break;
            }
        }
    }
    return out;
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
    case 0x11: // Flush_Occurred: handle
        if (p.size() >= 2) {
            detail = std::format(" handle={}", Handle(p, 0));
        }
        break;
    case 0x1A: // Data_Buffer_Overflow: link type (0x00 SCO, 0x01 ACL)
        if (p.size() >= 1) {
            detail = std::format(" link={}", p[0] == 0x00 ? "SCO" : p[0] == 0x01 ? "ACL" : "?");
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

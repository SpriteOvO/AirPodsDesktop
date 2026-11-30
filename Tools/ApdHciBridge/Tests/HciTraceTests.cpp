//
// Tests for the HCI metadata decoder. Packets are built from the layouts in the Bluetooth Core
// Specification, Vol 4, Part E, section 7, with made-up addresses and keys. The main property
// under test is the allowlist: names always, safe fields only, never addresses or keys.
//

#include "HciTrace.h"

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

#define CHECK_EQ(actual, expected)                                                                 \
    do {                                                                                           \
        const std::string a_ = (actual);                                                           \
        const std::string e_ = (expected);                                                         \
        if (a_ != e_) {                                                                            \
            std::fprintf(                                                                          \
                stderr, "%s:%d: expected \"%s\" got \"%s\"\n", __FILE__, __LINE__, e_.c_str(),     \
                a_.c_str());                                                                       \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (false)

using Bytes = std::vector<uint8_t>;

void DescribesCommands()
{
    CHECK_EQ(
        Hci::DescribeCommand(Bytes{0x1A, 0x0C, 0x01, 0x03}).text,
        "HCI cmd Write_Scan_Enable scan=inquiry+page");
    CHECK_EQ(
        Hci::DescribeCommand(Bytes{0x1A, 0x0C, 0x01, 0x00}).text,
        "HCI cmd Write_Scan_Enable scan=none");
    CHECK_EQ(
        Hci::DescribeCommand(Bytes{0x1C, 0x0C, 0x04, 0x00, 0x08, 0x12, 0x00}).text,
        "HCI cmd Write_Page_Scan_Activity interval=2048 window=18");
    CHECK_EQ(
        Hci::DescribeCommand(Bytes{0x06, 0x04, 0x03, 0x0B, 0x20, 0x13}).text,
        "HCI cmd Disconnect handle=11 reason=0x13");
    // Accept_Connection_Request: the address must not appear, only the role.
    const auto accept =
        Hci::DescribeCommand(Bytes{0x09, 0x04, 0x07, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0x01});
    CHECK_EQ(accept.text, "HCI cmd Accept_Connection_Request role=peripheral");
    // Create_Connection (13 parameter bytes): name only.
    Bytes create{0x05, 0x04, 0x0D};
    create.resize(16, 0xA5);
    CHECK_EQ(Hci::DescribeCommand(create).text, "HCI cmd Create_Connection");
    CHECK_EQ(
        Hci::DescribeCommand(Bytes{0x42, 0x20, 0x06, 0x01, 0x00, 0, 0, 0, 0}).text,
        "HCI cmd LE_Set_Extended_Scan_Enable enable=1");
    CHECK_EQ(Hci::DescribeCommand(Bytes{0x99, 0xFC, 0x00}).text, "HCI cmd Vendor_0x099");
    CHECK_EQ(Hci::DescribeCommand(Bytes{0x77, 0x0C, 0x00}).text, "HCI cmd Opcode_0x0C77");
    CHECK_EQ(
        Hci::DescribeCommand(Bytes{0x1A, 0x0C, 0x02, 0x03}).text,
        "HCI cmd Write_Scan_Enable (plen 2 but 1 bytes)");
    CHECK_EQ(Hci::DescribeCommand(Bytes{0x1A}).text, "HCI cmd (short, 1 bytes)");
    CHECK(
        Hci::DescribeCommand(Bytes{0x35, 0x0C, 0x00}).noisyKey ==
        "Host_Number_Of_Completed_Packets");
}

void KeepsSecretsOut()
{
    // Link_Key_Request_Reply: BD_ADDR (6) + link key (16).
    Bytes reply{0x0B, 0x04, 0x16};
    for (int i = 0; i < 22; ++i) {
        reply.push_back(static_cast<uint8_t>(0xC0 + i));
    }
    CHECK_EQ(Hci::DescribeCommand(reply).text, "HCI cmd Link_Key_Request_Reply");
    // Link_Key_Notification: BD_ADDR (6) + key (16) + key type.
    Bytes notify{0x18, 0x17};
    for (int i = 0; i < 23; ++i) {
        notify.push_back(static_cast<uint8_t>(0xC0 + i));
    }
    CHECK_EQ(Hci::DescribeEvent(notify).text, "HCI evt Link_Key_Notification");
    // LE_Long_Term_Key_Request_Reply: handle + LTK (16).
    Bytes ltk{0x1A, 0x20, 0x12};
    ltk.resize(21, 0xEE);
    CHECK_EQ(Hci::DescribeCommand(ltk).text, "HCI cmd LE_Long_Term_Key_Request_Reply");
}

void DescribesEvents()
{
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x0E, 0x04, 0x01, 0x1A, 0x0C, 0x00}).text,
        "HCI evt Command_Complete Write_Scan_Enable status=ok");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x0E, 0x05, 0x01, 0x19, 0x0C, 0x00, 0x02}).text,
        "HCI evt Command_Complete Read_Scan_Enable status=ok scan=page");
    // Read_BD_ADDR's return value is an address: status only.
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x0E, 0x0A, 0x01, 0x09, 0x10, 0x00, 1, 2, 3, 4, 5, 6}).text,
        "HCI evt Command_Complete Read_BD_ADDR status=ok");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x0F, 0x04, 0x00, 0x01, 0x05, 0x04}).text,
        "HCI evt Command_Status Create_Connection status=ok");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x0F, 0x04, 0x0C, 0x01, 0x05, 0x04}).text,
        "HCI evt Command_Status Create_Connection status=0x0C");
    // Connection_Request: address and class of device skipped.
    CHECK_EQ(
        Hci::DescribeEvent(
            Bytes{0x04, 0x0A, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0x18, 0x04, 0x24, 0x01})
            .text,
        "HCI evt Connection_Request link=ACL");
    CHECK_EQ(
        Hci::DescribeEvent(
            Bytes{0x03, 0x0B, 0x00, 0x0B, 0x00, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0x01, 0x00})
            .text,
        "HCI evt Connection_Complete status=ok handle=11 link=ACL encryption=0");
    CHECK_EQ(
        Hci::DescribeEvent(
            Bytes{0x03, 0x0B, 0x04, 0x00, 0x00, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0x01, 0x00})
            .text,
        "HCI evt Connection_Complete status=0x04 handle=0 link=ACL encryption=0");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x05, 0x04, 0x00, 0x0B, 0x00, 0x13}).text,
        "HCI evt Disconnection_Complete status=ok handle=11 reason=0x13");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x14, 0x06, 0x00, 0x0B, 0x00, 0x02, 0x20, 0x03}).text,
        "HCI evt Mode_Change status=ok handle=11 mode=sniff interval=800");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x3E, 0x13, 0x0A, 0x00, 0x40, 0x00, 0x00, 1,  2,  3, 4,
                                 5,    6,    7,    8,    9,    10,   11,   12, 13, 14})
            .text,
        "HCI evt LE_Enhanced_Connection_Complete status=ok handle=64 role=central");
    const auto adv = Hci::DescribeEvent(Bytes{0x3E, 0x03, 0x0D, 0x01, 0x00});
    CHECK_EQ(adv.text, "HCI evt LE_Extended_Advertising_Report");
    CHECK_EQ(adv.noisyKey, "LE_Extended_Advertising_Report");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x13, 0x05, 0x01, 0x0B, 0x00, 0x01, 0x00}).noisyKey,
        "Number_Of_Completed_Packets");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x0E, 0x04, 0x01}).text,
        "HCI evt Command_Complete (plen 4 but 1 bytes; not one whole event)");
    CHECK_EQ(Hci::DescribeEvent(Bytes{0x0E}).text, "HCI evt (short, 1 bytes)");
    CHECK_EQ(Hci::DescribeEvent(Bytes{0x77, 0x00}).text, "HCI evt Event_0x77");
}

void DescribesBufferSizesAndFlushing()
{
    // Read_Buffer_Size: status, ACL len 1021, SCO len 96, ACL num 4, SCO num 6.
    CHECK_EQ(
        Hci::DescribeEvent(
            Bytes{0x0E, 0x0B, 0x01, 0x05, 0x10, 0x00, 0xFD, 0x03, 0x60, 0x04, 0x00, 0x06, 0x00})
            .text,
        "HCI evt Command_Complete Read_Buffer_Size status=ok acl_len=1021 sco_len=96 "
        "acl_num=4 sco_num=6");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x0E, 0x07, 0x01, 0x02, 0x20, 0x00, 0xFB, 0x00, 0x0F}).text,
        "HCI evt Command_Complete LE_Read_Buffer_Size status=ok le_acl_len=251 le_acl_num=15");
    CHECK_EQ(
        Hci::DescribeCommand(Bytes{0x33, 0x0C, 0x07, 0xFD, 0x03, 0x40, 0x10, 0x00, 0x08, 0x00})
            .text,
        "HCI cmd Host_Buffer_Size acl_len=1021 sco_len=64 acl_num=16 sco_num=8");
    CHECK_EQ(
        Hci::DescribeCommand(Bytes{0x31, 0x0C, 0x01, 0x01}).text,
        "HCI cmd Set_Controller_To_Host_Flow_Control enable=1");
    CHECK_EQ(
        Hci::DescribeCommand(Bytes{0x08, 0x0C, 0x02, 0x00, 0x01}).text, "HCI cmd Flush handle=256");
    CHECK_EQ(
        Hci::DescribeCommand(Bytes{0x28, 0x0C, 0x04, 0x00, 0x01, 0x20, 0x00}).text,
        "HCI cmd Write_Automatic_Flush_Timeout handle=256 timeout=32");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x11, 0x02, 0x00, 0x01}).text,
        "HCI evt Flush_Occurred handle=256");
    CHECK_EQ(
        Hci::DescribeEvent(Bytes{0x1A, 0x01, 0x00}).text, "HCI evt Data_Buffer_Overflow link=SCO");
    CHECK(Hci::CommandCompleteStatus(Bytes{0x0E, 0x04, 0x01, 0x05, 0x10, 0x00}, 0x1005) == 0);
}

void DescribesL2capSignaling()
{
    // tx, handle 256 PB=start: L2CAP len 8, CID 1, Connection_Request id 3 PSM 0x1001 SCID 0x0041.
    const auto conn = Hci::DescribeAcl(
        Bytes{
            0x00, 0x21, 0x0C, 0x00, 0x08, 0x00, 0x01, 0x00, 0x02, 0x03, 0x04, 0x00, 0x01, 0x10,
            0x41, 0x00},
        true);
    CHECK(conn.size() == 1);
    if (conn.size() == 1) {
        CHECK_EQ(conn[0].text, "L2CAP tx h=256 Connection_Request id=3 psm=0x1001 scid=0x0041");
    }

    // rx: two commands in one frame: Connection_Response then Configuration_Request with an
    // option (MTU) that must not be decoded.
    const auto two = Hci::DescribeAcl(
        Bytes{0x00, 0x21, 0x1C, 0x00, 0x18, 0x00, 0x01, 0x00, 0x03, 0x03, 0x08,
              0x00, 0x50, 0x00, 0x41, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x07,
              0x08, 0x00, 0x41, 0x00, 0x00, 0x00, 0x01, 0x02, 0x9A, 0x02},
        false);
    CHECK(two.size() == 2);
    if (two.size() == 2) {
        CHECK_EQ(
            two[0].text,
            "L2CAP rx h=256 Connection_Response id=3 dcid=0x0050 scid=0x0041 result=0 status=0");
        CHECK_EQ(two[1].text, "L2CAP rx h=256 Configuration_Request id=7 dcid=0x0041 flags=0");
    }

    // A data frame on a dynamic channel and an SMP frame are only counted.
    const auto data =
        Hci::DescribeAcl(Bytes{0x00, 0x21, 0x06, 0x00, 0x02, 0x00, 0x50, 0x00, 0xAA, 0xBB}, false);
    CHECK(data.size() == 1 && data[0].text.empty() && data[0].noisyKey == "ACL rx dynamic");
    const auto smp =
        Hci::DescribeAcl(Bytes{0x00, 0x21, 0x06, 0x00, 0x02, 0x00, 0x06, 0x00, 0x01, 0x02}, true);
    CHECK(smp.size() == 1 && smp[0].text.empty() && smp[0].noisyKey == "ACL tx SMP");
    // Continuation fragment (PB 0b01).
    const auto cont = Hci::DescribeAcl(Bytes{0x00, 0x11, 0x02, 0x00, 0x01, 0x02}, false);
    CHECK(cont.size() == 1 && cont[0].noisyKey == "ACL rx continuation");
    // Signaling longer than the fragment, and a packet longer than the transfer.
    CHECK_EQ(
        Hci::DescribeAcl(Bytes{0x00, 0x21, 0x06, 0x00, 0x20, 0x00, 0x01, 0x00, 0x02, 0x03}, true)[0]
            .text,
        "L2CAP tx h=256 signaling split over fragments (not decoded)");
    CHECK_EQ(
        Hci::DescribeAcl(Bytes{0x00, 0x21, 0x40, 0x00, 0x01}, true)[0].text,
        "ACL tx (truncated packet)");
    // LE: credit-based connection request on CID 5.
    const auto le = Hci::DescribeAcl(
        Bytes{0x00, 0x28, 0x12, 0x00, 0x0E, 0x00, 0x05, 0x00, 0x14, 0x01, 0x0A,
              0x00, 0x80, 0x00, 0x40, 0x00, 0x00, 0x02, 0xF7, 0x00, 0x05, 0x00},
        true);
    CHECK(le.size() == 1);
    if (le.size() == 1) {
        CHECK_EQ(
            le[0].text, "L2CAP tx h=2048 LE_Credit_Based_Connection_Request id=1 psm=0x0080 "
                        "scid=0x0040 mtu=512 mps=247 credits=5");
    }
}

void TracksAclHandles()
{
    const auto open =
        Hci::AclHandleChange(Bytes{0x03, 0x0B, 0x00, 0x00, 0x01, 1, 2, 3, 4, 5, 6, 0x01, 0x00});
    CHECK(open && open->open && open->handle == 256);
    const auto sco =
        Hci::AclHandleChange(Bytes{0x03, 0x0B, 0x00, 0x01, 0x01, 1, 2, 3, 4, 5, 6, 0x00, 0x00});
    CHECK(!sco); // SCO link type is not ACL
    const auto failed =
        Hci::AclHandleChange(Bytes{0x03, 0x0B, 0x04, 0x00, 0x00, 1, 2, 3, 4, 5, 6, 0x01, 0x00});
    CHECK(!failed);
    const auto closed = Hci::AclHandleChange(Bytes{0x05, 0x04, 0x00, 0x00, 0x01, 0x13});
    CHECK(closed && !closed->open && closed->handle == 256);
    const auto le = Hci::AclHandleChange(Bytes{0x3E, 0x05, 0x0A, 0x00, 0x00, 0x08, 0x00});
    CHECK(le && le->open && le->handle == 2048);
    CHECK(Hci::FirstAclHandle(Bytes{0x00, 0x21, 0x00, 0x00}) == 256);
    CHECK(!Hci::FirstAclHandle(Bytes{0x00}));
}

void DetectsFailedReset()
{
    CHECK(Hci::ResetCompleteStatus(Bytes{0x0E, 0x04, 0x01, 0x03, 0x0C, 0x01}) == 0x01);
    CHECK(Hci::ResetCompleteStatus(Bytes{0x0E, 0x04, 0x01, 0x03, 0x0C, 0x00}) == 0x00);
    CHECK(!Hci::ResetCompleteStatus(Bytes{0x0E, 0x04, 0x01, 0x1A, 0x0C, 0x01})); // other command
    CHECK(!Hci::ResetCompleteStatus(Bytes{0x0F, 0x04, 0x01, 0x01, 0x03, 0x0C})); // Command_Status
    CHECK(!Hci::ResetCompleteStatus(Bytes{0x0E, 0x04, 0x01, 0x03, 0x0C}));       // truncated
}

void FoldsNoisyPackets()
{
    Hci::Tracer t(5000);
    const Hci::Described nocp{"x", "Number_Of_Completed_Packets"};
    const Hci::Described adv{"y", "LE_Advertising_Report"};
    const Hci::Described conn{"HCI evt Connection_Request link=ACL", {}};

    CHECK(t.Feed(nocp, 0).empty());
    CHECK(t.Feed(nocp, 100).empty());
    CHECK(t.Feed(adv, 200).empty());
    auto lines = t.Feed(conn, 300);
    CHECK(lines.size() == 2);
    if (lines.size() == 2) {
        CHECK_EQ(lines[0], "HCI (counted) LE_Advertising_Reportx1 Number_Of_Completed_Packetsx2");
        CHECK_EQ(lines[1], conn.text);
    }
    // Nothing counted: the line alone.
    lines = t.Feed(conn, 400);
    CHECK(lines.size() == 1);
    // A long noisy stretch is summarized once per interval.
    CHECK(t.Feed(nocp, 1000).empty());
    CHECK(t.Feed(nocp, 5399).empty());
    lines = t.Feed(nocp, 5400);
    CHECK(lines.size() == 1);
    if (lines.size() == 1) {
        CHECK_EQ(lines[0], "HCI (counted) Number_Of_Completed_Packetsx3");
    }
    CHECK(t.Feed(nocp, 5500).empty());
}

} // namespace

int main()
{
    DescribesCommands();
    KeepsSecretsOut();
    DescribesEvents();
    FoldsNoisyPackets();
    DetectsFailedReset();
    DescribesBufferSizesAndFlushing();
    DescribesL2capSignaling();
    TracksAclHandles();

    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("All HciTrace tests passed");
    return EXIT_SUCCESS;
}

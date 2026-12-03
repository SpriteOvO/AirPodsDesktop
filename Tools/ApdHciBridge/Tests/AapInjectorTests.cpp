//
// Tests for the I8 proxy (Source/AapInjector.h). Packets follow the HCI and L2CAP layouts of the
// Bluetooth Core Specification (Vol 4 Part E section 5.4 and 7; Vol 3 Part A section 4). The peer
// address is made up.
//

#include "AapInjector.h"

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

using Bytes = std::vector<uint8_t>;
using State = Hci::AapInjector::State;

constexpr uint16_t kPeer = 0x0100;                                      // handle 256
constexpr uint16_t kOther = 0x0200;                                     // handle 512
const std::array<uint8_t, 6> kAddr{0x11, 0x22, 0x33, 0x44, 0x55, 0x66}; // HCI order

void Put16(Bytes &b, uint16_t v)
{
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>(v >> 8));
}

uint16_t U16(const Bytes &b, size_t at)
{
    return static_cast<uint16_t>(b[at] | (b[at + 1] << 8));
}

Bytes ReadBufferSizeComplete(uint16_t aclNum)
{
    Bytes e{0x0E, 0x0B, 0x01, 0x05, 0x10, 0x00, 0xFD, 0x03, 0x60};
    Put16(e, aclNum);
    Put16(e, 6);
    return e;
}

Bytes ConnectionComplete(uint16_t handle, const std::array<uint8_t, 6> &addr)
{
    Bytes e{0x03, 0x0B, 0x00};
    Put16(e, handle);
    e.insert(e.end(), addr.begin(), addr.end());
    e.push_back(0x01);
    e.push_back(0x00);
    return e;
}

Bytes EncryptionChange(uint16_t handle)
{
    Bytes e{0x08, 0x04, 0x00};
    Put16(e, handle);
    e.push_back(0x02);
    return e;
}

Bytes Nocp(uint16_t handle, uint16_t count)
{
    Bytes e{0x13, 0x05, 0x01};
    Put16(e, handle);
    Put16(e, count);
    return e;
}

// One ACL packet (PB start) carrying one L2CAP frame.
Bytes Acl(uint16_t handle, uint16_t cid, const Bytes &payload, uint8_t pb = 0x02)
{
    Bytes p;
    Put16(p, static_cast<uint16_t>(handle | (pb << 12)));
    Put16(p, static_cast<uint16_t>(payload.size() + 4));
    Put16(p, static_cast<uint16_t>(payload.size()));
    Put16(p, cid);
    p.insert(p.end(), payload.begin(), payload.end());
    return p;
}

Bytes Signal(uint8_t code, uint8_t id, const Bytes &data)
{
    Bytes s{code, id};
    Put16(s, static_cast<uint16_t>(data.size()));
    s.insert(s.end(), data.begin(), data.end());
    return s;
}

Bytes Words(std::initializer_list<uint16_t> words)
{
    Bytes b;
    for (auto w : words) {
        Put16(b, w);
    }
    return b;
}

// The signaling command inside a proxy ACL packet: code, id, data.
struct Sent {
    uint8_t code{};
    uint8_t id{};
    Bytes data;
    uint16_t cid{};
};
Sent Parse(const Bytes &packet)
{
    Sent s;
    s.cid = U16(packet, 6);
    if (s.cid == 0x0001) {
        s.code = packet[8];
        s.id = packet[9];
        s.data.assign(packet.begin() + 12, packet.end());
    }
    else {
        s.data.assign(packet.begin() + 8, packet.end());
    }
    return s;
}

size_t Feed(Hci::AapInjector &inj, Bytes &transfer, int64_t now)
{
    return inj.OnControllerAcl(transfer, now);
}

void ParsesAddresses()
{
    const auto a = Hci::AapInjector::ParseAddress("66:55:44:33:22:11");
    CHECK(a && *a == kAddr);
    CHECK(Hci::AapInjector::ParseAddress("66-55-44-33-22-11"));
    CHECK(!Hci::AapInjector::ParseAddress("66:55:44:33:22"));
    CHECK(!Hci::AapInjector::ParseAddress("66:55:44:33:22:1G"));
    CHECK(!Hci::AapInjector::ParseAddress("66:55:44:33:22:11:00"));
}

void ReservesCreditsAndSplitsCompletions()
{
    Hci::AapInjector inj({kAddr});
    auto rbs = ReadBufferSizeComplete(4);
    inj.OnEvent(rbs, 0);
    CHECK(U16(rbs, 9) == 3); // the host is told one buffer fewer
    CHECK(inj.ProxyCredits() == 1);

    auto cc = ConnectionComplete(kPeer, kAddr);
    inj.OnEvent(cc, 0);
    auto enc = EncryptionChange(kPeer);
    inj.OnEvent(enc, 0);
    CHECK(inj.CurrentState() == State::Settling);

    // Host sends two packets, then the proxy opens (one credit), then the controller completes
    // all three: the host must see 2.
    inj.OnHostAcl(Acl(kPeer, 0x0041, Bytes(10, 0xAA)));
    inj.OnHostAcl(Acl(kPeer, 0x0041, Bytes(10, 0xAA)));
    inj.Tick(5000);
    CHECK(inj.CurrentState() == State::Connecting);
    auto ready = inj.TakeReady();
    CHECK(ready.size() == 1);
    CHECK(inj.ProxyCredits() == 0);
    auto nocp = Nocp(kPeer, 3);
    inj.OnEvent(nocp, 5001);
    CHECK(U16(nocp, 5) == 2);
    CHECK(inj.ProxyCredits() == 1);

    // Only the proxy's completion: the count becomes 0, the event stays.
    inj.Reset();
    inj.OnEvent(rbs = ReadBufferSizeComplete(4), 0);
    inj.OnEvent(cc = ConnectionComplete(kPeer, kAddr), 0);
    inj.OnEvent(enc = EncryptionChange(kPeer), 0);
    inj.Tick(5000);
    CHECK(inj.TakeReady().size() == 1);
    nocp = Nocp(kPeer, 1);
    inj.OnEvent(nocp, 5001);
    CHECK(U16(nocp, 5) == 0);

    // Another handle's completions are not touched.
    auto other = Nocp(kOther, 2);
    inj.OnEvent(other, 5002);
    CHECK(U16(other, 5) == 2);
}

void IgnoresOtherDevicesAndUnreservedSessions()
{
    Hci::AapInjector inj({kAddr});
    auto rbs = ReadBufferSizeComplete(4);
    inj.OnEvent(rbs, 0);
    std::array<uint8_t, 6> stranger{1, 2, 3, 4, 5, 6};
    auto cc = ConnectionComplete(kOther, stranger);
    inj.OnEvent(cc, 0);
    auto enc = EncryptionChange(kOther);
    inj.OnEvent(enc, 0);
    CHECK(inj.CurrentState() == State::Idle);

    // Without the Read_Buffer_Size rewrite (bridge started mid-session) nothing is sent.
    Hci::AapInjector late({kAddr});
    late.OnEvent(cc = ConnectionComplete(kPeer, kAddr), 0);
    late.OnEvent(enc = EncryptionChange(kPeer), 0);
    CHECK(late.CurrentState() == State::Done);
    late.Tick(100000);
    CHECK(late.TakeReady().empty());
}

void WaitsForHostFragments()
{
    Hci::AapInjector inj({kAddr});
    auto e = ReadBufferSizeComplete(4);
    inj.OnEvent(e, 0);
    inj.OnEvent(e = ConnectionComplete(kPeer, kAddr), 0);
    inj.OnEvent(e = EncryptionChange(kPeer), 0);

    // Host start fragment of a 30-byte PDU carrying only 10 bytes.
    Bytes start;
    Put16(start, kPeer | 0x0000);
    Put16(start, 14);
    Put16(start, 30);
    Put16(start, 0x0041);
    start.insert(start.end(), 10, 0xAA);
    inj.OnHostAcl(start);
    inj.Tick(5000);
    CHECK(inj.TakeReady().empty()); // mid-PDU
    Bytes cont;
    Put16(cont, kPeer | 0x1000);
    Put16(cont, 20);
    cont.insert(cont.end(), 20, 0xBB);
    inj.OnHostAcl(cont);
    CHECK(inj.TakeReady().size() == 1);
}

void RunsTheWholeChannel()
{
    Hci::AapInjector inj({kAddr, 1, 5000, 20000, 10000});
    auto e = ReadBufferSizeComplete(4);
    inj.OnEvent(e, 0);
    inj.OnEvent(e = ConnectionComplete(kPeer, kAddr), 0);
    // The host's last signaling identifier was 16.
    inj.OnHostAcl(Acl(kPeer, 0x0001, Signal(0x04, 16, Words({0x8911, 0}))));
    inj.OnEvent(e = EncryptionChange(kPeer), 1000);
    inj.Tick(5999);
    CHECK(inj.CurrentState() == State::Settling);
    inj.Tick(6000);
    auto ready = inj.TakeReady();
    CHECK(ready.size() == 1);
    auto conn = Parse(ready[0]);
    CHECK(conn.cid == 0x0001 && conn.code == 0x02);
    CHECK(conn.id == static_cast<uint8_t>(16 + 128));
    CHECK(U16(conn.data, 0) == 0x1001 && U16(conn.data, 2) == 0xFFFF);
    CHECK(U16(ready[0], 0) == kPeer); // PB 0b00
    e = Nocp(kPeer, 2);               // host's packet and the proxy's
    inj.OnEvent(e, 6010);
    CHECK(U16(e, 5) == 1);

    // Pending, then success, in one frame together with a host command (Information_Request).
    Bytes frame = Signal(0x03, conn.id, Words({0x0A05, 0xFFFF, 1, 0}));
    const Bytes hostCmd = Signal(0x0A, 9, Words({2}));
    frame.insert(frame.end(), hostCmd.begin(), hostCmd.end());
    Bytes rx = Acl(kPeer, 0x0001, frame);
    size_t n = Feed(inj, rx, 6050);
    CHECK(n == 4 + 4 + hostCmd.size()); // only the host's command is left
    CHECK(U16(rx, 2) == 4 + hostCmd.size() && U16(rx, 4) == hostCmd.size() && rx[8] == 0x0A);
    rx = Acl(kPeer, 0x0001, Signal(0x03, conn.id, Words({0x0A05, 0xFFFF, 0, 0})));
    CHECK(Feed(inj, rx, 6100) == 0); // all the proxy's: nothing for the host
    CHECK(inj.CurrentState() == State::Configuring);
    ready = inj.TakeReady();
    CHECK(ready.size() == 1);
    auto conf = Parse(ready[0]);
    CHECK(conf.code == 0x04 && U16(conf.data, 0) == 0x0A05);
    inj.OnEvent(e = Nocp(kPeer, 1), 6110);

    // The peer configures our CID with an MTU option; we answer without options.
    Bytes peerConf = Words({0xFFFF, 0});
    peerConf.insert(peerConf.end(), {0x01, 0x02, 0x3C, 0x02}); // MTU 572
    rx = Acl(kPeer, 0x0001, Signal(0x04, 140, peerConf));
    CHECK(Feed(inj, rx, 6150) == 0);
    rx = Acl(kPeer, 0x0001, Signal(0x05, conf.id, Words({0xFFFF, 0, 0})));
    CHECK(Feed(inj, rx, 6160) == 0);
    ready = inj.TakeReady();
    CHECK(ready.size() == 1); // one credit: the configuration response only
    auto confRsp = Parse(ready[0]);
    CHECK(confRsp.code == 0x05 && confRsp.id == 140 && U16(confRsp.data, 0) == 0x0A05);
    CHECK(U16(confRsp.data, 4) == 0);
    CHECK(inj.CurrentState() == State::Handshaking);
    inj.OnEvent(e = Nocp(kPeer, 1), 6170);
    ready = inj.TakeReady();
    CHECK(ready.size() == 1);
    auto hs = Parse(ready[0]);
    CHECK(hs.cid == 0x0A05 && hs.data.size() == 16 && hs.data[4] == 0x01);
    inj.OnEvent(e = Nocp(kPeer, 1), 6180);

    // Handshake response on our CID, then the subscription goes out.
    rx = Acl(kPeer, 0xFFFF, Bytes{0x01, 0x00, 0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x03});
    CHECK(Feed(inj, rx, 7200) == 0);
    CHECK(inj.CurrentState() == State::Subscribed);
    ready = inj.TakeReady();
    CHECK(ready.size() == 1);
    auto sub = Parse(ready[0]);
    CHECK(sub.cid == 0x0A05 && sub.data.size() == 10 && sub.data[4] == 0x0F);
    CHECK(sub.data[6] == 0xFF && sub.data[7] == 0xFF && sub.data[8] == 0xFF && sub.data[9] == 0xFF);
    inj.OnEvent(e = Nocp(kPeer, 1), 7210);
    // Then the host capabilities (0x4D, 14 bytes), on the next credit.
    ready = inj.TakeReady();
    CHECK(ready.size() == 1);
    auto caps = Parse(ready[0]);
    CHECK(caps.cid == 0x0A05 && caps.data.size() == 14 && caps.data[4] == 0x4D);
    CHECK(caps.data[6] == 0xFF && caps.data[7] == 0x00);
    inj.OnEvent(e = Nocp(kPeer, 1), 7220);

    // A battery notification is consumed; a data frame on Windows' CID is not.
    rx = Acl(kPeer, 0xFFFF, Bytes{0x04, 0x00, 0x04, 0x00, 0x04, 0x00, 0x01, 0x02, 0x01, 0x50});
    CHECK(Feed(inj, rx, 7360) == 0);
    rx = Acl(kPeer, 0x0041, Bytes(20, 0xCC));
    CHECK(Feed(inj, rx, 7361) == rx.size());

    // Hold over: close, and the response finishes.
    inj.Tick(27200);
    CHECK(inj.CurrentState() == State::Closing);
    ready = inj.TakeReady();
    CHECK(ready.size() == 1);
    auto disc = Parse(ready[0]);
    CHECK(disc.code == 0x06 && U16(disc.data, 0) == 0x0A05 && U16(disc.data, 2) == 0xFFFF);
    rx = Acl(kPeer, 0x0001, Signal(0x07, disc.id, Words({0x0A05, 0xFFFF})));
    CHECK(Feed(inj, rx, 27300) == 0);
    CHECK(inj.CurrentState() == State::Done);

    // Logs carry no address and no payload bytes.
    for (const auto &line : inj.TakeLog()) {
        CHECK(line.find("11:22") == std::string::npos && line.find("66:55") == std::string::npos);
    }
}

void HandlesRefusalAndPeerClose()
{
    Hci::AapInjector inj({kAddr});
    auto e = ReadBufferSizeComplete(4);
    inj.OnEvent(e, 0);
    inj.OnEvent(e = ConnectionComplete(kPeer, kAddr), 0);
    inj.OnEvent(e = EncryptionChange(kPeer), 0);
    inj.Tick(5000);
    auto conn = Parse(inj.TakeReady()[0]);
    Bytes rx = Acl(kPeer, 0x0001, Signal(0x03, conn.id, Words({0, 0xFFFF, 3, 0})));
    CHECK(Feed(inj, rx, 5100) == 0);
    CHECK(inj.CurrentState() == State::Done);

    // The peer closes an open channel: we answer, and reopen later while the link is up.
    Hci::AapInjector inj2({kAddr});
    inj2.OnEvent(e = ReadBufferSizeComplete(4), 0);
    inj2.OnEvent(e = ConnectionComplete(kPeer, kAddr), 0);
    inj2.OnEvent(e = EncryptionChange(kPeer), 0);
    inj2.Tick(5000);
    conn = Parse(inj2.TakeReady()[0]);
    rx = Acl(kPeer, 0x0001, Signal(0x03, conn.id, Words({0x0A05, 0xFFFF, 0, 0})));
    Feed(inj2, rx, 5100);
    rx = Acl(kPeer, 0x0001, Signal(0x06, 150, Words({0xFFFF, 0x0A05})));
    CHECK(Feed(inj2, rx, 5200) == 0);
    CHECK(inj2.CurrentState() == State::Settling);

    // The ACL drops mid-way: credits held by the proxy come back.
    Hci::AapInjector inj3({kAddr});
    inj3.OnEvent(e = ReadBufferSizeComplete(4), 0);
    inj3.OnEvent(e = ConnectionComplete(kPeer, kAddr), 0);
    inj3.OnEvent(e = EncryptionChange(kPeer), 0);
    inj3.Tick(5000);
    CHECK(inj3.TakeReady().size() == 1);
    CHECK(inj3.ProxyCredits() == 0);
    e = Bytes{0x05, 0x04, 0x00, 0x00, 0x01, 0x08};
    inj3.OnEvent(e, 6000);
    CHECK(inj3.ProxyCredits() == 1);
    CHECK(inj3.CurrentState() == State::Idle);

    // A proxy packet that never reached the controller gives its credit back and does not
    // steal a later host completion.
    Hci::AapInjector inj4({kAddr});
    inj4.OnEvent(e = ReadBufferSizeComplete(4), 0);
    inj4.OnEvent(e = ConnectionComplete(kPeer, kAddr), 0);
    inj4.OnEvent(e = EncryptionChange(kPeer), 0);
    inj4.Tick(5000);
    CHECK(inj4.TakeReady().size() == 1);
    inj4.OnProxySendFailed();
    CHECK(inj4.ProxyCredits() == 1);
    inj4.OnHostAcl(Acl(kPeer, 0x0041, Bytes(4, 0xAA)));
    e = Nocp(kPeer, 1);
    inj4.OnEvent(e, 5100);
    CHECK(U16(e, 5) == 1); // the host's, untouched

    // HCI_Reset from the host forgets everything.
    inj3.OnHostCommand(Bytes{0x03, 0x0C, 0x00});
    CHECK(inj3.ProxyCredits() == 0 && inj3.CurrentState() == State::Idle);
}

// Opens the channel up to Subscribed; returns the remote CID used.
uint16_t OpenChannel(Hci::AapInjector &inj, int64_t &now)
{
    Bytes e = ReadBufferSizeComplete(4);
    inj.OnEvent(e, now);
    inj.OnEvent(e = ConnectionComplete(kPeer, kAddr), now);
    inj.OnEvent(e = EncryptionChange(kPeer), now);
    now += 5000;
    inj.Tick(now);
    auto conn = Parse(inj.TakeReady()[0]);
    Bytes rx = Acl(kPeer, 0x0001, Signal(0x03, conn.id, Words({0x0A05, 0xFFFF, 0, 0})));
    Feed(inj, rx, now);
    inj.OnEvent(e = Nocp(kPeer, 1), now);
    auto conf = Parse(inj.TakeReady()[0]);
    rx = Acl(kPeer, 0x0001, Signal(0x04, 140, Words({0xFFFF, 0})));
    Feed(inj, rx, now);
    rx = Acl(kPeer, 0x0001, Signal(0x05, conf.id, Words({0xFFFF, 0, 0})));
    Feed(inj, rx, now);
    for (int k = 0; k < 4; ++k) { // config response, handshake
        inj.OnEvent(e = Nocp(kPeer, 1), now);
        inj.TakeReady();
    }
    rx = Acl(kPeer, 0xFFFF, Bytes{0x01, 0x00, 0x04, 0x00});
    Feed(inj, rx, now);
    inj.OnEvent(e = Nocp(kPeer, 1), now);
    inj.TakeReady(); // subscription
    inj.OnEvent(e = Nocp(kPeer, 1), now);
    inj.TakeReady(); // host capabilities
    inj.OnEvent(e = Nocp(kPeer, 1), now);
    return 0x0A05;
}

void KeepsTheChannelAndServesTheApp()
{
    Hci::AapInjector::Options o{kAddr};
    o.holdMs = 0;
    Hci::AapInjector inj(o);
    int64_t now = 0;
    OpenChannel(inj, now);
    CHECK(inj.ChannelUp());
    inj.Tick(now + 3600'000);
    CHECK(inj.ChannelUp()); // persistent: no hold deadline
    CHECK(!inj.NextDeadline());

    // Packets for the app; keys are never forwarded.
    Bytes rx = Acl(kPeer, 0xFFFF, Bytes{0x04, 0x00, 0x04, 0x00, 0x06, 0x00, 0x00, 0x00});
    Feed(inj, rx, now);
    rx = Acl(kPeer, 0xFFFF, Bytes{0x04, 0x00, 0x04, 0x00, 0x31, 0x00, 0x02, 0x01});
    Feed(inj, rx, now);
    auto sdus = inj.TakeRxSdus();
    CHECK(sdus.size() == 1 && sdus[0][4] == 0x06);
    CHECK(inj.TakeRxSdus().empty());

    // The app may send control commands only.
    const Bytes noiseControl{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x0D, 0x02, 0x00, 0x00, 0x00};
    CHECK(Hci::AapInjector::AppSduAllowed(noiseControl));
    CHECK(!Hci::AapInjector::AppSduAllowed(Bytes{0x04, 0x00, 0x04, 0x00, 0x30, 0x00, 0x05, 0x00}));
    CHECK(!Hci::AapInjector::AppSduAllowed(Bytes{0x04, 0x00, 0x04, 0x00, 0x1A, 0x00, 0x41}));
    // Only the listening mode (1-4) and "allow off": not other settings, not other values.
    CHECK(Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x34, 0x01, 0x00, 0x00, 0x00}));
    CHECK(!Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x0A, 0x02, 0x00, 0x00, 0x00})); // ear detection
    CHECK(!Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x0D, 0x05, 0x00, 0x00, 0x00}));
    CHECK(!Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x0D, 0x02, 0x00, 0x00, 0x01}));
    CHECK(!Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x34, 0x02, 0x00, 0x00, 0x00}));
    // Conversation Awareness (0x28) and Personalized Volume (0x26): 01 on or 02 off only.
    for (const uint8_t id : Bytes{0x28, 0x26, 0x1B, 0x35}) {
        CHECK(Hci::AapInjector::AppSduAllowed(
            Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, id, 0x01, 0x00, 0x00, 0x00}));
        CHECK(Hci::AapInjector::AppSduAllowed(
            Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, id, 0x02, 0x00, 0x00, 0x00}));
        CHECK(!Hci::AapInjector::AppSduAllowed(
            Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, id, 0x00, 0x00, 0x00, 0x00}));
        CHECK(!Hci::AapInjector::AppSduAllowed(
            Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, id, 0x03, 0x00, 0x00, 0x00}));
    }
    // Press-and-hold duration (0x18): 0-2.
    CHECK(Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x18, 0x02, 0x00, 0x00, 0x00}));
    CHECK(!Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x18, 0x03, 0x00, 0x00, 0x00}));
    // Tone volume (0x1F): level 0-100, then 0x50; nothing else in the second byte.
    CHECK(Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x1F, 0x50, 0x50, 0x00, 0x00}));
    CHECK(!Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x1F, 0x50, 0x00, 0x00, 0x00}));
    CHECK(!Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x1F, 0x65, 0x50, 0x00, 0x00}));
    // A second byte is refused for every other setting.
    CHECK(!Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x35, 0x01, 0x50, 0x00, 0x00}));
    // Adaptive strength (0x2E): 0-100.
    for (const uint8_t level : Bytes{0, 50, 100}) {
        CHECK(Hci::AapInjector::AppSduAllowed(
            Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x2E, level, 0x00, 0x00, 0x00}));
    }
    CHECK(!Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x2E, 101, 0x00, 0x00, 0x00}));
    // Press-and-hold modes (0x1A): bits 01-08 only, at least two of them.
    for (const uint8_t mask : Bytes{0x03, 0x06, 0x0C, 0x0F, 0x0A}) {
        CHECK(Hci::AapInjector::AppSduAllowed(
            Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x1A, mask, 0x00, 0x00, 0x00}));
    }
    for (const uint8_t mask : Bytes{0x00, 0x01, 0x04, 0x08, 0x10, 0x13, 0xFF}) {
        CHECK(!Hci::AapInjector::AppSduAllowed(
            Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x1A, mask, 0x00, 0x00, 0x00}));
    }
    // Rename (0x1A, LinuxPods aap/rename.md): the app does not rename the AirPods (AapAccess.md
    // 8.32), so the bridge refuses it.
    CHECK(!Hci::AapInjector::AppSduAllowed(
        Bytes{0x04, 0x00, 0x04, 0x00, 0x1A, 0x00, 0x01, 0x04, 0x00, 'N', 'e', 'w', '!'}));
    CHECK(inj.SendAppSdu(noiseControl));
    auto ready = inj.TakeReady();
    CHECK(ready.size() == 1);
    auto sent = Parse(ready[0]);
    CHECK(sent.cid == 0x0A05 && sent.data == noiseControl);
}

void ReopensAfterThePeerCloses()
{
    Hci::AapInjector::Options o{kAddr};
    o.holdMs = 0;
    o.retryMs = 15000;
    o.maxRetries = 1;
    Hci::AapInjector inj(o);
    int64_t now = 0;
    OpenChannel(inj, now);
    Bytes rx = Acl(kPeer, 0x0001, Signal(0x06, 150, Words({0xFFFF, 0x0A05})));
    Feed(inj, rx, now);
    CHECK(inj.CurrentState() == State::Settling); // retry scheduled
    CHECK(!inj.SendAppSdu(Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x0D, 0x02, 0, 0, 0}));
    CHECK(inj.TakeReady().size() == 1); // the disconnection response
    Bytes e = Nocp(kPeer, 1);
    inj.OnEvent(e, now);
    inj.Tick(now + 15000);
    CHECK(inj.CurrentState() == State::Connecting);
    // Refused this time: no retries left.
    auto conn = Parse(inj.TakeReady()[0]);
    rx = Acl(kPeer, 0x0001, Signal(0x03, conn.id, Words({0, 0xFFFF, 4, 0})));
    Feed(inj, rx, now + 15100);
    CHECK(inj.CurrentState() == State::Done);
}

// A device that only answers under the peer's address has no link key. Its signaling and its
// frames on the proxy's CID must reach the host untouched and never open or feed the channel.
void TakesNothingFromAnUnencryptedPeer()
{
    Hci::AapInjector::Options o{kAddr};
    o.retryMs = 15000;
    o.maxRetries = 3;
    Hci::AapInjector inj(o);
    auto e = ReadBufferSizeComplete(4);
    inj.OnEvent(e, 0);
    inj.OnEvent(e = ConnectionComplete(kPeer, kAddr), 0);

    // Disconnection_Request for the proxy's CID: this used to schedule a reopen from Idle.
    Bytes rx = Acl(kPeer, 0x0001, Signal(0x06, 150, Words({0xFFFF, 0x0A05})));
    const Bytes disc = rx;
    CHECK(Feed(inj, rx, 100) == disc.size());
    CHECK(rx == disc);
    CHECK(inj.CurrentState() == State::Idle);
    CHECK(inj.TakeReady().empty());

    // A data frame on the proxy's CID is the host's to reject, not the proxy's to consume.
    rx =
        Acl(kPeer, 0xFFFF, Bytes{0x04, 0x00, 0x04, 0x00, 0x04, 0x00, 0x01, 0x01, 0x64, 0x00, 0x01});
    const Bytes data = rx;
    CHECK(Feed(inj, rx, 200) == data.size());
    CHECK(rx == data);
    CHECK(inj.TakeRxSdus().empty());

    inj.Tick(100000);
    CHECK(inj.CurrentState() == State::Idle);
    CHECK(inj.TakeReady().empty());

    // Once the link is encrypted the channel opens as usual, and it is dropped without a retry
    // if encryption is switched off again.
    inj.OnEvent(e = EncryptionChange(kPeer), 200000);
    CHECK(inj.CurrentState() == State::Settling);
    Bytes off{0x08, 0x04, 0x00};
    Put16(off, kPeer);
    off.push_back(0x00);
    inj.OnEvent(off, 200100);
    CHECK(inj.CurrentState() == State::Done);
    rx = disc;
    CHECK(Feed(inj, rx, 200200) == disc.size());
    inj.Tick(400000);
    CHECK(inj.TakeReady().empty());
}

// The app cannot build a backlog without end while the controller frees no buffer: beyond the
// limit a setting is refused, not queued.
void BoundsTheAppBacklog()
{
    Hci::AapInjector::Options o{kAddr};
    o.holdMs = 0;
    Hci::AapInjector inj(o);
    int64_t now = 0;
    OpenChannel(inj, now);
    inj.TakeReady();
    const Bytes setting{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x0D, 0x02, 0, 0, 0};
    size_t accepted = 0;
    bool last = true;
    for (int i = 0; i < 200; ++i) {
        last = inj.SendAppSdu(setting);
        accepted += last ? 1 : 0;
    }
    CHECK(accepted > 0);
    CHECK(accepted <= Hci::AapInjector::kMaxTxQueue);
    CHECK(!last);
}

} // namespace

int main()
{
    ParsesAddresses();
    ReservesCreditsAndSplitsCompletions();
    IgnoresOtherDevicesAndUnreservedSessions();
    WaitsForHostFragments();
    RunsTheWholeChannel();
    HandlesRefusalAndPeerClose();
    KeepsTheChannelAndServesTheApp();
    ReopensAfterThePeerCloses();
    TakesNothingFromAnUnencryptedPeer();
    BoundsTheAppBacklog();

    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("All AapInjector tests passed");
    return EXIT_SUCCESS;
}

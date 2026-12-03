#pragma once

//
// The bridge's listening socket on 127.0.0.1, bound once and kept for the life of the process.
//
// The usbip-win2 client knows the bridge only as host:port; it cannot tell the bridge from any
// other program that answers there. While the bridge holds the port (SO_EXCLUSIVEADDRUSE) nobody
// else can, so the port is taken as early as possible and never given up: not when the radio is
// removed, not between two sessions. A listener owned by each UsbIpServer left the port free
// whenever no radio was open.
//

#include <winsock2.h>

#include <cstdint>
#include <string>

namespace Bridge {

class LoopbackListener
{
public:
    LoopbackListener() = default;
    LoopbackListener(const LoopbackListener &) = delete;
    LoopbackListener &operator=(const LoopbackListener &) = delete;
    ~LoopbackListener();

    // Binds and listens. Returns true at once when already open. On failure `error` names the
    // process that holds the port, when Windows tells.
    bool Open(uint16_t port, std::string &error);

    [[nodiscard]] SOCKET Socket() const
    {
        return _socket;
    }

    // Closes every connection that arrived while nothing serves, so a client fails at once and
    // retries later instead of waiting on a silent socket.
    void RefusePending();

private:
    SOCKET _socket{INVALID_SOCKET};
    bool _wsaStarted{false};
};

} // namespace Bridge

#include "LoopbackListener.h"

#include <ws2tcpip.h>

#include <iphlpapi.h>

#include <optional>
#include <vector>

namespace Bridge {

namespace {

// The process listening on 127.0.0.1:port (or on every address), from the TCP table.
std::optional<DWORD> ListenerProcessId(uint16_t port)
{
    std::vector<uint8_t> buffer(16 * 1024);
    for (int attempt = 0; attempt < 4; ++attempt) {
        auto size = static_cast<ULONG>(buffer.size());
        const DWORD result = GetExtendedTcpTable(
            buffer.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
        if (result == ERROR_INSUFFICIENT_BUFFER) {
            buffer.resize(size + 4096);
            continue;
        }
        if (result != NO_ERROR) {
            return std::nullopt;
        }
        const auto *table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID *>(buffer.data());
        for (DWORD i = 0; i < table->dwNumEntries; ++i) {
            const auto &row = table->table[i];
            if (static_cast<u_short>(row.dwLocalPort) == htons(port) &&
                (row.dwLocalAddr == htonl(INADDR_LOOPBACK) || row.dwLocalAddr == 0))
            {
                return row.dwOwningPid;
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}

} // namespace

LoopbackListener::~LoopbackListener()
{
    if (_socket != INVALID_SOCKET) {
        closesocket(_socket);
    }
    if (_wsaStarted) {
        WSACleanup();
    }
}

bool LoopbackListener::Open(uint16_t port, std::string &error)
{
    if (_socket != INVALID_SOCKET) {
        return true;
    }
    if (!_wsaStarted) {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            error = "WSAStartup failed";
            return false;
        }
        _wsaStarted = true;
    }

    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        error = "socket failed: " + std::to_string(WSAGetLastError());
        return false;
    }
    BOOL exclusive = TRUE;
    setsockopt(
        s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char *>(&exclusive),
        sizeof(exclusive));

    // Loopback only, by design: the bridge must never be reachable from the network.
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        const int code = WSAGetLastError();
        error = "bind 127.0.0.1:" + std::to_string(port) + " failed: " + std::to_string(code);
        if (code == WSAEADDRINUSE || code == WSAEACCES) {
            // Another program answering here would be taken for the bridge by the USB/IP client.
            const auto owner = ListenerProcessId(port);
            error += owner ? " (the port is held by process " + std::to_string(*owner) + ")"
                           : " (the port is held by another process)";
        }
        closesocket(s);
        return false;
    }
    if (listen(s, 1) == SOCKET_ERROR) {
        error = "listen failed: " + std::to_string(WSAGetLastError());
        closesocket(s);
        return false;
    }
    _socket = s;
    return true;
}

void LoopbackListener::RefusePending()
{
    if (_socket == INVALID_SOCKET) {
        return;
    }
    for (;;) {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(_socket, &readable);
        timeval none{0, 0};
        if (select(0, &readable, nullptr, nullptr, &none) <= 0) {
            return;
        }
        const SOCKET s = accept(_socket, nullptr, nullptr);
        if (s == INVALID_SOCKET) {
            return;
        }
        linger abort{1, 0}; // reset, so the client sees a refusal and not a clean close
        setsockopt(s, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char *>(&abort), sizeof(abort));
        closesocket(s);
    }
}

} // namespace Bridge

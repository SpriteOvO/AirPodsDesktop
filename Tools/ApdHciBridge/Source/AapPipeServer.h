//
// The named pipe the AirPodsDesktop app connects to (AapPipeProtocol.h). One client at a time,
// local only (PIPE_REJECT_REMOTE_CLIENTS), and only SYSTEM, administrators and interactively
// logged-on users may open it (Docs/Research/AapAccess.md 3.6).
//
// One thread does everything on the pipe: accepting, reading, and writing what other threads
// queued with Publish. So a slow or stuck client can only lose its own connection; it never
// blocks the bridge.
//

#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace Bridge {

class AapPipeServer
{
public:
    // An AAP SDU from the app; returns whether the bridge accepted it.
    using SendHandler = std::function<bool(std::span<const uint8_t>)>;
    // Encoded messages to send first to a client that just connected (status, replay).
    using GreetHandler = std::function<std::vector<std::vector<uint8_t>>()>;

    AapPipeServer(SendHandler onSend, GreetHandler onConnect);
    ~AapPipeServer();
    AapPipeServer(const AapPipeServer &) = delete;
    AapPipeServer &operator=(const AapPipeServer &) = delete;

    bool Start(std::string &error);
    void Stop();

    // Thread-safe. Dropped when no client is connected.
    void Publish(std::vector<uint8_t> message);

private:
    HANDLE CreateInstance();
    void Serve(HANDLE pipe);
    bool WriteAll(HANDLE pipe, const std::vector<uint8_t> &bytes);

    SendHandler _onSend;
    GreetHandler _onConnect;
    std::thread _thread;
    HANDLE _stop{nullptr};
    HANDLE _queued{nullptr};
    std::atomic<bool> _clientConnected{false};
    // Pipe thread only: refusals of clients outside the console session, logged in batches.
    ULONGLONG _lastRefusalLogMs{0};
    unsigned _refusedSinceLog{0};
    std::mutex _queueMutex;
    std::deque<std::vector<uint8_t>> _queue;
    void *_security{nullptr}; // PSECURITY_DESCRIPTOR, freed with LocalFree
};

} // namespace Bridge

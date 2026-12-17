#pragma once
// Thin RAII wrapper over Winsock. All waits go through select() in short slices,
// so any wait can be aborted from another thread with an atomic flag.
#include <winsock2.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace et {

// WSAStartup / WSACleanup for the lifetime of the object.
class NetInit {
public:
    NetInit();
    ~NetInit();
    NetInit(const NetInit&) = delete;
    NetInit& operator=(const NetInit&) = delete;
};

std::string WsaErrorText(int code);

class Socket {
public:
    Socket() = default;
    explicit Socket(SOCKET s) : s_(s) {}
    ~Socket() { Close(); }
    Socket(Socket&& o) noexcept : s_(o.s_) { o.s_ = INVALID_SOCKET; }
    Socket& operator=(Socket&& o) noexcept;
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    // Throw NetError.
    static Socket ConnectTcp(const std::string& ip, uint16_t port, int timeoutMs);
    static Socket ListenTcp(uint16_t port, int backlog = 16);
    static Socket BindUdp(uint16_t port, bool broadcast);  // port 0: any

    // Waits up to timeoutMs for a client; returns an invalid socket on timeout.
    Socket Accept(int timeoutMs, std::string* peerIp = nullptr);
    bool WaitReadable(int timeoutMs) const;
    void SetSendTimeout(int ms);

    void SendAll(const void* data, size_t n);
    // Reads exactly n bytes. Fails if no data arrives for timeoutMs;
    // `abort` is checked every 200 ms.
    void RecvExact(void* data, size_t n, int timeoutMs, const std::atomic<bool>* abort = nullptr);
    // One datagram; returns its size, or -1 on timeout.
    int RecvFrom(void* data, size_t n, int timeoutMs, std::string* fromIp);
    void SendTo(const void* data, size_t n, const std::string& ip, uint16_t port);

    void Shutdown();  // wakes up the other side; safe to call from any thread
    void Close();
    bool Valid() const { return s_ != INVALID_SOCKET; }
    uint16_t LocalPort() const;

private:
    SOCKET s_ = INVALID_SOCKET;
};

}  // namespace et

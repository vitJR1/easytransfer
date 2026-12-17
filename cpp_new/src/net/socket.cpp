#include "net/socket.h"

#include <ws2tcpip.h>

#include <algorithm>
#include <climits>

#include "core/errors.h"
#include "core/util.h"

namespace et {
namespace {

NetError LastError(const char* what) {
    const int code = WSAGetLastError();
    return NetError(std::string(what) + ": " + WsaErrorText(code), code == WSAETIMEDOUT);
}

sockaddr_in MakeAddr(const std::string& ip, uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (ip.empty()) a.sin_addr.s_addr = INADDR_ANY;
    else if (inet_pton(AF_INET, ip.c_str(), &a.sin_addr) != 1) throw NetError("некорректный адрес " + ip);
    return a;
}

std::string AddrToString(const sockaddr_in& a) {
    char buf[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &a.sin_addr, buf, sizeof(buf));
    return buf;
}

}  // namespace

NetInit::NetInit() {
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
}
NetInit::~NetInit() { WSACleanup(); }

std::string WsaErrorText(int code) {
    switch (code) {
        case WSAECONNREFUSED: return "соединение отклонено";
        case WSAECONNRESET: return "соединение сброшено";
        case WSAECONNABORTED: return "соединение прервано";
        case WSAETIMEDOUT: return "тайм-аут";
        case WSAEHOSTUNREACH:
        case WSAENETUNREACH: return "устройство недоступно";
        case WSAEADDRINUSE: return "порт занят";
        case WSAESHUTDOWN: return "соединение закрыто";
    }
    wchar_t* msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                   (LPWSTR)&msg, 0, nullptr);
    std::wstring text = msg ? msg : L"";
    LocalFree(msg);
    while (!text.empty() && (text.back() == L'\n' || text.back() == L'\r' || text.back() == L'.')) text.pop_back();
    return text.empty() ? "ошибка " + std::to_string(code) : ToUtf8(text);
}

Socket& Socket::operator=(Socket&& o) noexcept {
    if (this != &o) {
        Close();
        s_ = o.s_;
        o.s_ = INVALID_SOCKET;
    }
    return *this;
}

Socket Socket::ConnectTcp(const std::string& ip, uint16_t port, int timeoutMs) {
    Socket s(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!s.Valid()) throw LastError("socket");
    const sockaddr_in a = MakeAddr(ip, port);
    u_long nb = 1;
    ioctlsocket(s.s_, FIONBIO, &nb);
    if (connect(s.s_, (const sockaddr*)&a, sizeof(a)) == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK)
        throw LastError("подключение");
    fd_set wr, ex;
    FD_ZERO(&wr);
    FD_ZERO(&ex);
    FD_SET(s.s_, &wr);
    FD_SET(s.s_, &ex);
    timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    const int r = select(0, nullptr, &wr, &ex, &tv);
    if (r == 0) throw NetError("устройство не отвечает", true);
    if (r < 0) throw LastError("подключение");
    int err = 0, len = sizeof(err);
    getsockopt(s.s_, SOL_SOCKET, SO_ERROR, (char*)&err, &len);
    if (FD_ISSET(s.s_, &ex) || err) {
        WSASetLastError(err ? err : WSAECONNREFUSED);
        throw LastError("подключение");
    }
    nb = 0;
    ioctlsocket(s.s_, FIONBIO, &nb);
    const BOOL nodelay = TRUE;
    setsockopt(s.s_, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));
    return s;
}

Socket Socket::ListenTcp(uint16_t port, int backlog) {
    Socket s(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!s.Valid()) throw LastError("socket");
    // Exclusive: a second copy of the program must not steal the port.
    const BOOL excl = TRUE;
    setsockopt(s.s_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&excl, sizeof(excl));
    const sockaddr_in a = MakeAddr("", port);
    if (bind(s.s_, (const sockaddr*)&a, sizeof(a)) == SOCKET_ERROR) throw LastError(("порт " + std::to_string(port)).c_str());
    if (listen(s.s_, backlog) == SOCKET_ERROR) throw LastError("listen");
    return s;
}

Socket Socket::BindUdp(uint16_t port, bool broadcast) {
    Socket s(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (!s.Valid()) throw LastError("socket");
    const BOOL on = TRUE;
    if (broadcast) setsockopt(s.s_, SOL_SOCKET, SO_BROADCAST, (const char*)&on, sizeof(on));
    if (port) {
        setsockopt(s.s_, SOL_SOCKET, SO_REUSEADDR, (const char*)&on, sizeof(on));
        const sockaddr_in a = MakeAddr("", port);
        if (bind(s.s_, (const sockaddr*)&a, sizeof(a)) == SOCKET_ERROR) throw LastError("udp bind");
    }
    return s;
}

Socket Socket::Accept(int timeoutMs, std::string* peerIp) {
    if (!WaitReadable(timeoutMs)) return Socket();
    sockaddr_in a{};
    int len = sizeof(a);
    SOCKET c = accept(s_, (sockaddr*)&a, &len);
    if (c == INVALID_SOCKET) throw LastError("accept");
    if (peerIp) *peerIp = AddrToString(a);
    const BOOL nodelay = TRUE;
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));
    return Socket(c);
}

bool Socket::WaitReadable(int timeoutMs) const {
    if (!Valid()) throw NetError("соединение закрыто");
    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(s_, &rd);
    timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    const int r = select(0, &rd, nullptr, nullptr, &tv);
    if (r < 0) throw LastError("select");
    return r > 0;
}

void Socket::SetSendTimeout(int ms) {
    const DWORD t = (DWORD)ms;
    setsockopt(s_, SOL_SOCKET, SO_SNDTIMEO, (const char*)&t, sizeof(t));
}

void Socket::SendAll(const void* data, size_t n) {
    const char* p = static_cast<const char*>(data);
    while (n > 0) {
        const int chunk = (int)std::min<size_t>(n, INT_MAX / 2);
        const int r = send(s_, p, chunk, 0);
        if (r == SOCKET_ERROR) throw LastError("отправка");
        p += r;
        n -= (size_t)r;
    }
}

void Socket::RecvExact(void* data, size_t n, int timeoutMs, const std::atomic<bool>* abort) {
    char* p = static_cast<char*>(data);
    double deadline = NowSeconds() + timeoutMs / 1000.0;
    while (n > 0) {
        if (abort && abort->load()) throw NetError("соединение прервано");
        const double left = deadline - NowSeconds();
        if (left <= 0) throw NetError("нет данных от собеседника", true);
        if (!WaitReadable((int)std::min(left * 1000.0, 200.0) + 1)) continue;
        const int r = recv(s_, p, (int)std::min<size_t>(n, INT_MAX / 2), 0);
        if (r == 0) throw NetError("соединение закрыто");
        if (r == SOCKET_ERROR) throw LastError("приём");
        p += r;
        n -= (size_t)r;
        deadline = NowSeconds() + timeoutMs / 1000.0;  // the timeout is about silence, not total time
    }
}

int Socket::RecvFrom(void* data, size_t n, int timeoutMs, std::string* fromIp) {
    if (!WaitReadable(timeoutMs)) return -1;
    sockaddr_in a{};
    int len = sizeof(a);
    const int r = recvfrom(s_, static_cast<char*>(data), (int)n, 0, (sockaddr*)&a, &len);
    if (r == SOCKET_ERROR) {
        // Windows reports an ICMP "port unreachable" from an earlier sendto as an error here.
        if (WSAGetLastError() == WSAECONNRESET || WSAGetLastError() == WSAEMSGSIZE) return -1;
        throw LastError("udp");
    }
    if (fromIp) *fromIp = AddrToString(a);
    return r;
}

void Socket::SendTo(const void* data, size_t n, const std::string& ip, uint16_t port) {
    const sockaddr_in a = MakeAddr(ip, port);
    sendto(s_, static_cast<const char*>(data), (int)n, 0, (const sockaddr*)&a, sizeof(a));
}

void Socket::Shutdown() {
    if (Valid()) shutdown(s_, SD_BOTH);
}

void Socket::Close() {
    if (Valid()) {
        closesocket(s_);
        s_ = INVALID_SOCKET;
    }
}

uint16_t Socket::LocalPort() const {
    sockaddr_in a{};
    int len = sizeof(a);
    getsockname(s_, (sockaddr*)&a, &len);
    return ntohs(a.sin_port);
}

}  // namespace et

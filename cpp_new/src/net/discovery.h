#pragma once
// Finding devices in the local network: every kAnnounceInterval each copy broadcasts
// a small UDP datagram (id, name, TCP port, whether it accepts files) and collects others'.
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include "net/socket.h"

namespace et {

struct Peer {
    std::string id;
    std::string name;
    std::string ip;
    uint16_t port = 0;
    bool receiving = false;
    double seen = 0;  // NowSeconds() of the last announcement
};

class Discovery {
public:
    Discovery(uint16_t discoveryPort, uint16_t transferPort, std::string deviceId, std::string name,
              std::function<bool()> isReceiving);
    ~Discovery();

    void Start();  // throws NetError
    void Stop();
    void Announce();  // right now (e.g. after "receiving" changed)
    std::map<std::string, Peer> Peers();

    std::function<void()> onChange;  // the list or a status changed (called from the listener thread)

private:
    void ListenLoop();
    void AnnounceLoop();

    const uint16_t discoveryPort_, transferPort_;
    const std::string id_, name_;
    std::function<bool()> isReceiving_;

    Socket in_, out_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::map<std::string, Peer> peers_;
    std::atomic<bool> stop_{false};
    std::thread listen_, announce_;
};

}  // namespace et

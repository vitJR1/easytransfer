#pragma once
// The facade the UI works with: discovery + sender + receiver + settings.
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/config.h"
#include "net/discovery.h"
#include "transfer/model.h"
#include "transfer/receiver.h"
#include "transfer/sender.h"

namespace et {

class TransferService {
public:
    struct Callbacks {
        AskFn ask;                                         // incoming request (worker thread, may block)
        std::function<void(std::shared_ptr<Transfer>)> onNew;  // a transfer appeared (any thread)
        std::function<void()> onChange;                    // something changed: redraw (any thread)
    };

    TransferService(Settings settings, Callbacks cb);
    ~TransferService();

    void Start();  // throws NetError when the port is busy (the program is already running)
    void Stop();   // cancels unfinished transfers

    const std::string& Name() const { return name_; }
    const std::string& DeviceId() const { return deviceId_; }
    uint16_t TransferPort() const { return receiver_.Port(); }
    uint16_t DiscoveryPort() const { return settings_.discoveryPort; }

    bool Receiving() const { return receiver_.receiving; }
    void SetReceiving(bool on);
    std::filesystem::path SaveDir() const { return receiver_.SaveDir(); }
    void SetSaveDir(std::filesystem::path dir) { receiver_.SetSaveDir(std::move(dir)); }

    std::map<std::string, Peer> Peers();
    std::shared_ptr<Transfer> Send(const Peer& peer, std::vector<std::filesystem::path> paths);

    void SetChunkDelay(double seconds) { sender_.chunkDelay = seconds; }  // tests only

private:
    Settings settings_;
    std::string deviceId_, name_;
    Receiver receiver_;
    Sender sender_;
    std::unique_ptr<Discovery> discovery_;
};

}  // namespace et

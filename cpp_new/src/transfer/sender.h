#pragma once
// Sending files: handshake, pause, cancel, reconnect and resume from the last byte.
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/thread_group.h"
#include "net/discovery.h"
#include "transfer/model.h"
#include "transfer/paths.h"

namespace et {

class Sender {
public:
    using OnNew = std::function<void(std::shared_ptr<Transfer>)>;
    using Resolve = std::function<std::optional<Peer>(const std::string& peerId)>;  // current address

    Sender(std::string deviceName, OnNew onNew, Resolve resolve, std::function<void()> onChange);
    ~Sender();

    std::shared_ptr<Transfer> Send(const Peer& peer, std::vector<std::filesystem::path> paths);
    void Stop();  // cancels unfinished transfers and waits for their threads

    std::atomic<double> chunkDelay{0};  // artificial slowdown, tests only

private:
    struct LinkState;
    void Run(const std::shared_ptr<OutgoingTransfer>& t, Peer peer, std::vector<std::filesystem::path> paths);
    void Session(OutgoingTransfer& t, const std::string& ip, uint16_t port, const std::string& hello, const SourceSet& src,
                 double& retryUntil);
    void SendFile(OutgoingTransfer& t, Connection& conn, LinkState& ls, uint32_t index, const SourceFile& f, uint64_t offset);
    static void Check(const Transfer& t, const LinkState& ls);
    static void ReadReplies(Transfer& t, Connection& conn, LinkState& ls);

    const std::string name_;
    OnNew onNew_;
    Resolve resolve_;
    std::function<void()> onChange_;
    std::atomic<bool> stopping_{false};
    std::mutex mu_;
    std::vector<std::weak_ptr<Transfer>> transfers_;
    ThreadGroup threads_;
};

}  // namespace et

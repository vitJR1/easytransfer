#pragma once
// Receiving: TCP server, sessions that survive reconnects, safe writes to disk.
#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/thread_group.h"
#include "net/socket.h"
#include "transfer/model.h"
#include "transfer/paths.h"

namespace et {

// (sender name, plan) -> accept? Called on a worker thread; may block until the user answers.
using AskFn = std::function<bool(const std::string& sender, const Plan& plan)>;

class Receiver {
public:
    Receiver(AskFn ask, std::function<void(std::shared_ptr<Transfer>)> onNew, std::function<void()> onChange);
    ~Receiver();

    void Start(uint16_t port);  // throws NetError (port busy: another copy is running)
    void Stop();

    std::atomic<bool> receiving{false};  // accept new transfers (started ones continue anyway)
    void SetSaveDir(std::filesystem::path dir);
    std::filesystem::path SaveDir() const;
    uint16_t Port() const { return port_; }

private:
    void AcceptLoop();
    void Maintenance();
    void Handle(Socket s, std::string ip);
    std::shared_ptr<IncomingTransfer> AcceptNew(Connection& conn, const std::string& ip, const Hello& hello);
    std::shared_ptr<IncomingTransfer> CreateSession(const std::string& id, const std::string& sender, const Plan& plan);
    void Receive(IncomingTransfer& t, const std::shared_ptr<Connection>& conn);
    void OnCancel(IncomingTransfer& t);
    static void Discard(IncomingTransfer& t);
    static void Reject(Connection& conn, ReplyStatus status, const std::string& reason);

    AskFn ask_;
    std::function<void(std::shared_ptr<Transfer>)> onNew_;
    std::function<void()> onChange_;

    Socket listen_;
    uint16_t port_ = 0;
    std::thread acceptThread_;
    ThreadGroup handlers_;
    std::atomic<bool> stop_{false};
    double lastMaintenance_ = 0;

    mutable std::mutex mu_;
    std::filesystem::path saveDir_;
    std::map<std::string, std::shared_ptr<IncomingTransfer>> sessions_;
    std::vector<std::weak_ptr<Connection>> live_;  // kicked on Stop
};

}  // namespace et

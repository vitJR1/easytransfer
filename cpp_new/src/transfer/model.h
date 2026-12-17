#pragma once
// A transfer (incoming or outgoing). The UI reads it and calls Pause/Resume/Cancel;
// the engine threads update it. All members are safe to use from any thread.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "net/protocol.h"

namespace et {

enum class Direction { Out, In };

enum class State {
    Preparing,     // sender: counting files
    Waiting,       // waiting for the receiver to accept
    Active,        // transferring (or paused: see Paused())
    Reconnecting,  // sender: connection lost, reconnecting
    Interrupted,   // receiver: connection lost, waiting for the sender
    Done,
    Error,
    Cancelled,
};

class Transfer {
public:
    Transfer(std::string id, Direction dir, std::string peer, std::string title);
    virtual ~Transfer() = default;
    Transfer(const Transfer&) = delete;
    Transfer& operator=(const Transfer&) = delete;

    const std::string id;
    const Direction direction;
    const std::string peer;

    // --- for the UI ---
    std::string Title() const;
    State GetState() const;
    std::string Message() const;
    uint64_t Total() const { return total_; }
    uint64_t DoneBytes() const { return done_; }
    uint64_t Count() const { return count_; }
    bool IsFolder() const { return isFolder_; }
    bool Paused() const { return paused_; }
    bool Cancelled() const { return cancelled_; }
    bool Finished() const { return finished_; }
    double FinishedAt() const { return finishedAt_; }
    double Speed() const;  // bytes/s over the last ~3 s
    std::filesystem::path Folder() const;

    void Pause();
    void Resume();
    void Cancel();

    // --- for the engine ---
    void SetTitle(std::string t);
    void SetTotals(uint64_t total, uint64_t count);
    void SetIsFolder(bool v) { isFolder_ = v; }
    void SetFolder(std::filesystem::path p);
    void SetState(State s, std::string message = {});
    void Finish(State s, std::string message);
    void SetPaused(bool v);  // pause from the other side: no frame is sent back
    void Add(uint64_t n);
    void SetDone(uint64_t n);  // after a (re)connect: progress restarts from the bytes on disk

    void Attach(std::shared_ptr<Connection> c);
    void Detach();
    std::shared_ptr<Connection> Link() const;
    void SendControl(Frame f);  // to the other side if connected; errors ignored

    // Wake up waiting engine threads (state, pause, cancel changed).
    void Wake();
    // Wait up to `seconds` until pred() is true (pred reads atomics only).
    template <class Pred>
    bool WaitFor(double seconds, Pred pred) {
        std::unique_lock lk(waitMu_);
        return cv_.wait_for(lk, std::chrono::duration<double>(seconds), pred);
    }

    std::function<void(Transfer&)> onCancel;  // set by the owner before the transfer is published
    std::function<void()> onChange;           // UI notification, may be empty

private:
    void Notify();

    mutable std::mutex mu_;  // strings, samples, link
    std::string title_, message_;
    std::filesystem::path folder_;
    std::deque<std::pair<double, uint64_t>> samples_;
    std::shared_ptr<Connection> link_;

    std::atomic<State> state_{State::Preparing};
    std::atomic<uint64_t> total_{0}, done_{0}, count_{0};
    std::atomic<bool> isFolder_{false}, paused_{false}, cancelled_{false}, finished_{false};
    std::atomic<double> finishedAt_{0};

    std::mutex waitMu_;
    std::condition_variable cv_;
};

class OutgoingTransfer : public Transfer {
public:
    OutgoingTransfer(std::string id, std::string peer, std::string title)
        : Transfer(std::move(id), Direction::Out, std::move(peer), std::move(title)) {}
    bool connectedOnce = false;  // the receiver accepted at least once (engine thread only)
};

struct IncomingFile {
    std::filesystem::path target;  // final path
    std::filesystem::path part;    // written here until complete
    uint64_t size = 0;
    bool completed = false;
};

class IncomingTransfer : public Transfer {
public:
    IncomingTransfer(std::string id, std::string peer, std::string title)
        : Transfer(std::move(id), Direction::In, std::move(peer), std::move(title)) {}
    std::vector<IncomingFile> files;
    std::vector<std::filesystem::path> createdDirs;  // top folders created for this transfer
    std::timed_mutex io;                             // one connection at a time works with the files
    std::atomic<double> interruptedAt{0};
};

}  // namespace et

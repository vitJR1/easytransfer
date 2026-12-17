#include "transfer/model.h"

#include "core/util.h"

namespace et {

Transfer::Transfer(std::string id_, Direction dir, std::string peer_, std::string title)
    : id(std::move(id_)), direction(dir), peer(std::move(peer_)), title_(std::move(title)) {}

std::string Transfer::Title() const {
    std::lock_guard lk(mu_);
    return title_;
}

State Transfer::GetState() const { return state_; }

std::string Transfer::Message() const {
    std::lock_guard lk(mu_);
    return message_;
}

std::filesystem::path Transfer::Folder() const {
    std::lock_guard lk(mu_);
    return folder_;
}

double Transfer::Speed() const {
    if (paused_ || state_ != State::Active) return 0;
    std::lock_guard lk(mu_);
    if (samples_.size() < 2) return 0;
    const auto& [t0, b0] = samples_.front();
    const auto& [t1, b1] = samples_.back();
    if (NowSeconds() - t1 > 2) return 0;
    return (double)(b1 - b0) / std::max(t1 - t0, 1e-3);
}

void Transfer::Pause() {
    if (finished_) return;
    paused_ = true;
    SendControl(Frame::Pause);
    Wake();
    Notify();
}

void Transfer::Resume() {
    if (finished_) return;
    paused_ = false;
    SendControl(Frame::Resume);
    Wake();
    Notify();
}

void Transfer::Cancel() {
    if (finished_ || cancelled_.exchange(true)) return;
    SendControl(Frame::Cancel);
    Wake();
    if (onCancel) onCancel(*this);
    Notify();
}

void Transfer::SetTitle(std::string t) {
    std::lock_guard lk(mu_);
    title_ = std::move(t);
}

void Transfer::SetTotals(uint64_t total, uint64_t count) {
    total_ = total;
    count_ = count;
}

void Transfer::SetFolder(std::filesystem::path p) {
    std::lock_guard lk(mu_);
    folder_ = std::move(p);
}

void Transfer::SetState(State s, std::string message) {
    {
        std::lock_guard lk(mu_);
        message_ = std::move(message);
    }
    state_ = s;
    Wake();
    Notify();
}

void Transfer::Finish(State s, std::string message) {
    {
        std::lock_guard lk(mu_);
        message_ = std::move(message);
    }
    paused_ = false;
    finishedAt_ = NowSeconds();
    state_ = s;
    finished_ = true;
    Wake();
    Notify();
}

void Transfer::SetPaused(bool v) {
    paused_ = v;
    Wake();
    Notify();
}

void Transfer::Add(uint64_t n) {
    const uint64_t d = done_ += n;
    const double now = NowSeconds();
    std::lock_guard lk(mu_);
    samples_.emplace_back(now, d);
    while (!samples_.empty() && now - samples_.front().first > 3) samples_.pop_front();
}

void Transfer::SetDone(uint64_t n) {
    done_ = n;
    std::lock_guard lk(mu_);
    samples_.clear();
}

void Transfer::Attach(std::shared_ptr<Connection> c) {
    std::lock_guard lk(mu_);
    link_ = std::move(c);
}

void Transfer::Detach() {
    std::lock_guard lk(mu_);
    link_.reset();
}

std::shared_ptr<Connection> Transfer::Link() const {
    std::lock_guard lk(mu_);
    return link_;
}

void Transfer::SendControl(Frame f) {
    if (auto c = Link()) {
        try {
            c->Send(f);
        } catch (const std::exception&) {
        }
    }
}

void Transfer::Wake() {
    { std::lock_guard lk(waitMu_); }
    cv_.notify_all();
}

void Transfer::Notify() {
    if (onChange) onChange();
}

}  // namespace et

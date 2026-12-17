#pragma once
// Owned worker threads: finished ones are joined on the next Spawn, the rest in JoinAll.
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace et {

class ThreadGroup {
public:
    ThreadGroup() = default;
    ThreadGroup(const ThreadGroup&) = delete;
    ThreadGroup& operator=(const ThreadGroup&) = delete;
    ~ThreadGroup() { JoinAll(); }

    template <class F>
    void Spawn(F&& fn) {
        auto done = std::make_shared<std::atomic<bool>>(false);
        std::thread th([f = std::forward<F>(fn), done]() mutable {
            try {
                f();
            } catch (...) {  // a worker must never take the process down
            }
            done->store(true);
        });
        std::lock_guard lk(mu_);
        Prune();
        threads_.push_back({std::move(th), std::move(done)});
    }

    void JoinAll() {
        std::vector<Entry> all;
        {
            std::lock_guard lk(mu_);
            all.swap(threads_);
        }
        for (Entry& e : all)
            if (e.th.joinable()) e.th.join();
    }

private:
    struct Entry {
        std::thread th;
        std::shared_ptr<std::atomic<bool>> done;
    };

    void Prune() {
        for (auto it = threads_.begin(); it != threads_.end();) {
            if (it->done->load()) {
                it->th.join();
                it = threads_.erase(it);
            } else {
                ++it;
            }
        }
    }

    std::mutex mu_;
    std::vector<Entry> threads_;
};

}  // namespace et

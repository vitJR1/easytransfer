#include "net/discovery.h"

#include <set>

#include "core/config.h"
#include "core/util.h"
#include "net/bytes.h"
#include "net/netinfo.h"

namespace et {
namespace {
constexpr char kMagic[3] = {'E', 'T', 'D'};
}

Discovery::Discovery(uint16_t discoveryPort, uint16_t transferPort, std::string deviceId, std::string name,
                     std::function<bool()> isReceiving)
    : discoveryPort_(discoveryPort), transferPort_(transferPort), id_(std::move(deviceId)), name_(std::move(name)),
      isReceiving_(std::move(isReceiving)) {}

Discovery::~Discovery() { Stop(); }

void Discovery::Start() {
    in_ = Socket::BindUdp(discoveryPort_, false);
    out_ = Socket::BindUdp(0, true);
    stop_ = false;
    listen_ = std::thread([this] { ListenLoop(); });
    announce_ = std::thread([this] { AnnounceLoop(); });
}

void Discovery::Stop() {
    {
        std::lock_guard lk(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (listen_.joinable()) listen_.join();
    if (announce_.joinable()) announce_.join();
    in_.Close();
    out_.Close();
}

void Discovery::Announce() {
    if (!out_.Valid()) return;
    Writer w;
    w.Raw(kMagic, 3);
    w.U8(kProtoVersion);
    w.Str(id_);
    w.Str(name_);
    w.U16(transferPort_);
    w.U8(isReceiving_() ? 1 : 0);
    std::set<std::string> targets{"255.255.255.255"};
    for (const LocalAddress& a : LocalAddresses()) targets.insert(a.broadcast);
    for (const std::string& t : targets) out_.SendTo(w.Data().data(), w.Data().size(), t, discoveryPort_);
}

void Discovery::AnnounceLoop() {
    std::unique_lock lk(mu_);
    while (!stop_) {
        lk.unlock();
        Announce();
        lk.lock();
        cv_.wait_for(lk, std::chrono::milliseconds((int)(kAnnounceInterval * 1000)), [&] { return stop_.load(); });
    }
}

void Discovery::ListenLoop() {
    char buf[2048];
    double lastPrune = NowSeconds();
    while (!stop_) {
        std::string from;
        int n = -1;
        try {
            n = in_.RecvFrom(buf, sizeof(buf), 300, &from);
        } catch (const std::exception&) {
            Sleep(300);
        }
        bool changed = false;
        if (n > 0) {
            try {
                Reader r(buf, (size_t)n);
                char magic[3];
                r.Raw(magic, 3);
                if (memcmp(magic, kMagic, 3) == 0 && r.U8() == kProtoVersion) {
                    Peer p;
                    p.id = r.Str(64);
                    p.name = r.Str(256);
                    p.port = r.U16();
                    p.receiving = r.U8() != 0;
                    p.ip = from;
                    p.seen = NowSeconds();
                    FromUtf8(p.name);  // valid UTF-8 only
                    if (p.id != id_ && !p.id.empty()) {
                        std::lock_guard lk(mu_);
                        auto it = peers_.find(p.id);
                        changed = it == peers_.end() || it->second.receiving != p.receiving || it->second.ip != p.ip ||
                                  it->second.name != p.name;
                        peers_[p.id] = std::move(p);
                    }
                }
            } catch (const std::exception&) {  // not ours or malformed
            }
        }
        if (NowSeconds() - lastPrune > 1.0) {
            lastPrune = NowSeconds();
            std::lock_guard lk(mu_);
            for (auto it = peers_.begin(); it != peers_.end();) {
                if (lastPrune - it->second.seen > kPeerTimeout) {
                    it = peers_.erase(it);
                    changed = true;
                } else {
                    ++it;
                }
            }
        }
        if (changed && onChange) onChange();
    }
}

std::map<std::string, Peer> Discovery::Peers() {
    std::lock_guard lk(mu_);
    return peers_;
}

}  // namespace et

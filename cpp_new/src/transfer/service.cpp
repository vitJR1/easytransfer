#include "transfer/service.h"

#include "core/settings_store.h"
#include "core/util.h"

namespace et {

TransferService::TransferService(Settings settings, Callbacks cb)
    : settings_(std::move(settings)),
      deviceId_(NewId()),
      name_(settings_.deviceName.empty() ? ComputerName() : settings_.deviceName.substr(0, 100)),
      receiver_(cb.ask, cb.onNew, cb.onChange),
      sender_(name_, cb.onNew,
              [this](const std::string& id) -> std::optional<Peer> {
                  auto peers = Peers();
                  if (auto it = peers.find(id); it != peers.end()) return it->second;
                  return std::nullopt;
              },
              cb.onChange) {
    receiver_.SetSaveDir(settings_.saveDir.empty() ? DefaultSaveDir() : settings_.saveDir);
    receiver_.receiving = settings_.receiving;
    if (settings_.discovery) {
        discovery_ = std::make_unique<Discovery>(settings_.discoveryPort, settings_.transferPort, deviceId_, name_,
                                                 [this] { return receiver_.receiving.load(); });
        discovery_->onChange = cb.onChange;
    }
}

TransferService::~TransferService() { Stop(); }

void TransferService::Start() {
    receiver_.Start(settings_.transferPort);
    if (discovery_) discovery_->Start();
}

void TransferService::Stop() {
    sender_.Stop();
    receiver_.Stop();
    if (discovery_) discovery_->Stop();
}

void TransferService::SetReceiving(bool on) {
    receiver_.receiving = on;
    if (discovery_) discovery_->Announce();  // tell the others right away
}

std::map<std::string, Peer> TransferService::Peers() { return discovery_ ? discovery_->Peers() : std::map<std::string, Peer>{}; }

std::shared_ptr<Transfer> TransferService::Send(const Peer& peer, std::vector<std::filesystem::path> paths) {
    return sender_.Send(peer, std::move(paths));
}

}  // namespace et

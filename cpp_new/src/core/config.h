#pragma once
// Protocol constants, timeouts and per-instance settings.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace et {

inline constexpr char kAppName[] = "EasyTransfer";
inline constexpr wchar_t kAppNameW[] = L"EasyTransfer";
inline constexpr char kVersion[] = "3.0.0";
inline constexpr uint8_t kProtoVersion = 3;  // bump on incompatible protocol changes

inline constexpr size_t kChunk = 256 * 1024;             // data block size
inline constexpr size_t kMaxHeader = 64 * 1024 * 1024;   // file list limit

inline constexpr double kAnnounceInterval = 2.0;  // how often we announce ourselves, s
inline constexpr double kPeerTimeout = 7.0;       // silence after which a device disappears
inline constexpr int kConfirmTimeoutSec = 120;    // how long the receiver may think
inline constexpr int kIoTimeoutSec = 30;          // silence on a connection longer than this = drop
inline constexpr int kHeartbeatSec = 5;           // "alive" frames from the sender while paused
inline constexpr int kReconnectDelaySec = 3;      // pause between reconnect attempts
inline constexpr int kReconnectWindowSec = 600;   // the sender keeps reconnecting for 10 minutes
inline constexpr int kSessionTtlSec = 1800;       // the receiver keeps partial files for 30 minutes
inline constexpr int kFinishedTtlSec = 600;       // finished incoming sessions are remembered (for retries)

inline constexpr uint16_t kDefaultDiscoveryPort = 47800;  // UDP
inline constexpr uint16_t kDefaultTransferPort = 47801;   // TCP

struct Settings {
    uint16_t transferPort = kDefaultTransferPort;
    uint16_t discoveryPort = kDefaultDiscoveryPort;
    std::filesystem::path saveDir;  // empty: Downloads\EasyTransfer
    bool discovery = true;
    bool receiving = false;
    std::string deviceName;  // empty: the computer name
};

}  // namespace et

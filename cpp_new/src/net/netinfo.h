#pragma once
// Network interfaces of this computer.
#include <string>
#include <vector>

namespace et {

struct LocalAddress {
    std::string ip;         // "192.168.0.17"
    std::string broadcast;  // "192.168.0.255", from the real prefix length
    std::string adapter;    // friendly name, UTF-8
};

// Up, non-loopback IPv4 addresses (link-local 169.254.x.x skipped).
std::vector<LocalAddress> LocalAddresses();

}  // namespace et

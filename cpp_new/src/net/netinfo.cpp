#include "net/netinfo.h"

#include <winsock2.h>
#include <iphlpapi.h>
#include <ws2tcpip.h>

#include <vector>

#include "core/util.h"

namespace et {

std::vector<LocalAddress> LocalAddresses() {
    std::vector<LocalAddress> out;
    ULONG size = 16 * 1024;
    std::vector<unsigned char> buf;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && rc == ERROR_BUFFER_OVERFLOW; ++i) {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr,
                                  reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &size);
    }
    if (rc != NO_ERROR) return out;
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const auto* sin = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            const uint32_t ip = ntohl(sin->sin_addr.s_addr);
            if ((ip >> 24) == 127 || (ip >> 16) == 0xA9FE) continue;  // loopback, 169.254/16
            const uint8_t prefix = u->OnLinkPrefixLength;
            const uint32_t mask = prefix == 0 ? 0 : prefix >= 32 ? 0xFFFFFFFFu : ~((1u << (32 - prefix)) - 1);
            const uint32_t bcast = ip | ~mask;
            in_addr ia, ba;
            ia.s_addr = htonl(ip);
            ba.s_addr = htonl(bcast);
            char s1[INET_ADDRSTRLEN], s2[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &ia, s1, sizeof(s1));
            inet_ntop(AF_INET, &ba, s2, sizeof(s2));
            out.push_back({s1, s2, ToUtf8(a->FriendlyName ? a->FriendlyName : L"")});
        }
    }
    return out;
}

}  // namespace et

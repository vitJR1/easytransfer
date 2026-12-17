#pragma once
// Exceptions of the transfer engine. Network drops are NetError: they lead to a reconnect.
#include <stdexcept>
#include <string>

namespace et {

// Socket failure or silence. `timeout` tells a timeout from a closed/reset connection.
struct NetError : std::runtime_error {
    bool timeout;
    explicit NetError(const std::string& what, bool timeout = false) : std::runtime_error(what), timeout(timeout) {}
};

// The other side sent something that is not our protocol.
struct ProtocolError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The transfer was cancelled (by either side).
struct TransferCancelled : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// An error after which reconnecting is pointless (refused, a file changed while sending, ...).
struct FatalError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The receiver cannot write to its disk.
struct StorageError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

}  // namespace et

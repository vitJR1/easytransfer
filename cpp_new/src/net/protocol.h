#pragma once
// Transfer protocol over TCP.
//
// Everything is a frame: 1 byte type + 4 bytes length (big-endian) + payload.
//   1. sender   -> Hello: transfer id, sender name, files (path + size), empty dirs
//   2. receiver -> Reply: accepted (offsets already on disk) / complete / rejected / retry / cancelled
//   3. then frames both ways:
//        sender -> receiver: File (index, offset), Data, Heartbeat (while paused), End
//        receiver -> sender: Ack (all saved), Error (disk problem, text)
//        both ways:          Pause, Resume, Cancel
// Discovery is a UDP broadcast datagram (see discovery.h).
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "core/config.h"
#include "net/socket.h"

namespace et {

enum class Frame : uint8_t {
    Hello = 'S',
    Reply = 'A',
    File = 'F',
    Data = 'D',
    Heartbeat = 'H',
    End = 'E',
    Ack = 'K',
    Error = 'X',
    Pause = 'P',
    Resume = 'R',
    Cancel = 'C',
};

struct FrameIn {
    Frame type;
    std::string payload;
};

struct HelloFile {
    std::string path;  // relative, '/'-separated, UTF-8
    uint64_t size = 0;
};

struct Hello {
    uint8_t version = kProtoVersion;
    std::string id;      // transfer id: the same on every reconnect
    std::string sender;  // device name
    std::vector<HelloFile> files;
    std::vector<std::string> dirs;
};

enum class ReplyStatus : uint8_t { Ok = 0, Complete = 1, Rejected = 2, Retry = 3, Cancelled = 4 };

struct Reply {
    ReplyStatus status = ReplyStatus::Ok;
    std::string reason;
    bool paused = false;
    std::vector<uint64_t> offsets;  // bytes of each file already on the receiver's disk
    std::vector<uint8_t> done;      // file already complete
};

std::string EncodeHello(const Hello& h);
Hello DecodeHello(std::string_view payload);  // version is checked by the caller
std::string EncodeReply(const Reply& r);
Reply DecodeReply(std::string_view payload);
std::string EncodeFileStart(uint32_t index, uint64_t offset);
void DecodeFileStart(std::string_view payload, uint32_t& index, uint64_t& offset);

// One TCP connection used by two threads: a single reader, and writers serialized by a mutex.
class Connection {
public:
    explicit Connection(Socket s);

    void Send(Frame type, std::string_view payload = {});
    // Next frame. Throws NetError after timeoutMs of silence or once Kick() was called.
    FrameIn Recv(int timeoutMs, size_t maxLen = 2 * kChunk);
    // Wait until data is available (true) or timeoutMs passes (false); throws once kicked.
    bool WaitReadable(int timeoutMs);

    // Abort any wait and wake the other side. Safe from any thread.
    void Kick();
    bool Kicked() const { return kicked_.load(); }

private:
    Socket sock_;
    std::mutex wmu_;
    std::atomic<bool> kicked_{false};
};

}  // namespace et

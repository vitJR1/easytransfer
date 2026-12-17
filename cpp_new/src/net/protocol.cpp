#include "net/protocol.h"

#include "core/errors.h"
#include "net/bytes.h"

namespace et {
namespace {

constexpr char kMagic[3] = {'E', 'T', 'T'};
constexpr size_t kMaxPath = 4096;
constexpr uint32_t kMaxEntries = 1'000'000;

}  // namespace

std::string EncodeHello(const Hello& h) {
    Writer w;
    w.Raw(kMagic, 3);
    w.U8(h.version);
    w.Str(h.id);
    w.Str(h.sender);
    w.U32((uint32_t)h.files.size());
    for (const HelloFile& f : h.files) {
        w.Str(f.path);
        w.U64(f.size);
    }
    w.U32((uint32_t)h.dirs.size());
    for (const std::string& d : h.dirs) w.Str(d);
    return w.Take();
}

Hello DecodeHello(std::string_view payload) {
    Reader r(payload);
    char magic[3];
    r.Raw(magic, 3);
    if (memcmp(magic, kMagic, 3) != 0) throw ProtocolError("это не EasyTransfer");
    Hello h;
    h.version = r.U8();
    if (h.version != kProtoVersion) return h;  // the caller answers "different version"
    h.id = r.Str(64);
    h.sender = r.Str(256);
    const uint32_t nf = r.U32();
    if (nf > kMaxEntries) throw ProtocolError("слишком много файлов");
    h.files.reserve(nf);
    for (uint32_t i = 0; i < nf; ++i) {
        HelloFile f;
        f.path = r.Str(kMaxPath);
        f.size = r.U64();
        h.files.push_back(std::move(f));
    }
    const uint32_t nd = r.U32();
    if (nd > kMaxEntries) throw ProtocolError("слишком много папок");
    h.dirs.reserve(nd);
    for (uint32_t i = 0; i < nd; ++i) h.dirs.push_back(r.Str(kMaxPath));
    return h;
}

std::string EncodeReply(const Reply& rep) {
    Writer w;
    w.U8((uint8_t)rep.status);
    w.Str(rep.reason);
    w.U8(rep.paused ? 1 : 0);
    w.U32((uint32_t)rep.offsets.size());
    for (size_t i = 0; i < rep.offsets.size(); ++i) {
        w.U64(rep.offsets[i]);
        w.U8(i < rep.done.size() ? rep.done[i] : 0);
    }
    return w.Take();
}

Reply DecodeReply(std::string_view payload) {
    Reader r(payload);
    Reply rep;
    const uint8_t st = r.U8();
    if (st > (uint8_t)ReplyStatus::Cancelled) throw ProtocolError("неизвестный ответ");
    rep.status = (ReplyStatus)st;
    rep.reason = r.Str(4096);
    rep.paused = r.U8() != 0;
    const uint32_t n = r.U32();
    if (n > kMaxEntries) throw ProtocolError("некорректный ответ");
    rep.offsets.resize(n);
    rep.done.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
        rep.offsets[i] = r.U64();
        rep.done[i] = r.U8();
    }
    return rep;
}

std::string EncodeFileStart(uint32_t index, uint64_t offset) {
    Writer w;
    w.U32(index);
    w.U64(offset);
    return w.Take();
}

void DecodeFileStart(std::string_view payload, uint32_t& index, uint64_t& offset) {
    Reader r(payload);
    index = r.U32();
    offset = r.U64();
}

Connection::Connection(Socket s) : sock_(std::move(s)) { sock_.SetSendTimeout(kIoTimeoutSec * 1000); }

void Connection::Send(Frame type, std::string_view payload) {
    unsigned char head[5] = {(unsigned char)type, (unsigned char)(payload.size() >> 24), (unsigned char)(payload.size() >> 16),
                             (unsigned char)(payload.size() >> 8), (unsigned char)payload.size()};
    std::lock_guard lk(wmu_);
    if (kicked_) throw NetError("соединение прервано");
    sock_.SendAll(head, 5);
    if (!payload.empty()) sock_.SendAll(payload.data(), payload.size());
}

FrameIn Connection::Recv(int timeoutMs, size_t maxLen) {
    unsigned char head[5];
    sock_.RecvExact(head, 5, timeoutMs, &kicked_);
    const uint32_t len = (uint32_t)head[1] << 24 | (uint32_t)head[2] << 16 | (uint32_t)head[3] << 8 | head[4];
    const Frame type = (Frame)head[0];
    switch (type) {
        case Frame::Hello: case Frame::Reply: case Frame::File: case Frame::Data: case Frame::Heartbeat:
        case Frame::End: case Frame::Ack: case Frame::Error: case Frame::Pause: case Frame::Resume: case Frame::Cancel:
            break;
        default:
            throw ProtocolError("неизвестный кадр");
    }
    if (len > maxLen) throw ProtocolError("слишком большой кадр");
    FrameIn f{type, std::string(len, '\0')};
    if (len) sock_.RecvExact(f.payload.data(), len, timeoutMs, &kicked_);
    return f;
}

bool Connection::WaitReadable(int timeoutMs) {
    if (kicked_) throw NetError("соединение прервано");
    return sock_.WaitReadable(timeoutMs);
}

void Connection::Kick() {
    kicked_ = true;
    sock_.Shutdown();
}

}  // namespace et

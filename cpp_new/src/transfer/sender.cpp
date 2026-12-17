#include "transfer/sender.h"

#include <windows.h>

#include <thread>

#include "core/errors.h"
#include "core/util.h"

namespace fs = std::filesystem;

namespace et {

// What the receiver told us over the current connection (written by the reader thread).
struct Sender::LinkState {
    std::atomic<bool> acked{false}, remoteCancel{false}, dead{false}, hasError{false}, stopReader{false};
    mutable std::mutex mu;
    std::string error;
};

namespace {

// Read-only file handle that does not block others from writing (files in use can be sent).
class InFile {
public:
    explicit InFile(const fs::path& p) {
        h_ = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    }
    ~InFile() {
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
    }
    bool Ok() const { return h_ != INVALID_HANDLE_VALUE; }
    bool Seek(uint64_t off) {
        LARGE_INTEGER li;
        li.QuadPart = (LONGLONG)off;
        return SetFilePointerEx(h_, li, nullptr, FILE_BEGIN) != 0;
    }
    // Bytes read, 0 at end, -1 on error.
    long long Read(void* buf, size_t n) {
        DWORD got = 0;
        if (!ReadFile(h_, buf, (DWORD)n, &got, nullptr)) return -1;
        return got;
    }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

std::string LastErrorText() {
    wchar_t* msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, GetLastError(),
                   0, (LPWSTR)&msg, 0, nullptr);
    std::wstring text = msg ? msg : L"";
    LocalFree(msg);
    while (!text.empty() && (text.back() == L'\n' || text.back() == L'\r' || text.back() == L'.')) text.pop_back();
    return ToUtf8(text);
}

}  // namespace

Sender::Sender(std::string deviceName, OnNew onNew, Resolve resolve, std::function<void()> onChange)
    : name_(std::move(deviceName)), onNew_(std::move(onNew)), resolve_(std::move(resolve)), onChange_(std::move(onChange)) {}

Sender::~Sender() { Stop(); }

std::shared_ptr<Transfer> Sender::Send(const Peer& peer, std::vector<fs::path> paths) {
    std::string title;
    bool folder = false;
    for (const fs::path& p : paths) {
        std::error_code ec;
        folder = folder || fs::is_directory(p, ec);
    }
    if (paths.size() == 1) {
        title = ToUtf8(paths[0].filename().wstring());
        if (title.empty()) title = ToUtf8(paths[0].wstring());
    } else {
        title = ObjectsWord(paths.size());
    }
    auto t = std::make_shared<OutgoingTransfer>(NewId(), peer.name, title);
    t->SetIsFolder(folder);
    t->onChange = onChange_;
    {
        std::lock_guard lk(mu_);
        transfers_.push_back(t);
    }
    if (onNew_) onNew_(t);
    threads_.Spawn([this, t, peer, paths = std::move(paths)]() mutable { Run(t, std::move(peer), std::move(paths)); });
    return t;
}

void Sender::Stop() {
    stopping_ = true;
    std::vector<std::shared_ptr<Transfer>> live;
    {
        std::lock_guard lk(mu_);
        for (auto& w : transfers_)
            if (auto t = w.lock()) live.push_back(t);
    }
    for (auto& t : live) t->Cancel();
    threads_.JoinAll();
}

void Sender::Run(const std::shared_ptr<OutgoingTransfer>& tp, Peer peer, std::vector<fs::path> paths) {
    OutgoingTransfer& t = *tp;
    t.SetState(State::Preparing, "Подсчёт файлов…");
    SourceSet src;
    try {
        src = Collect(paths);
    } catch (const std::exception& e) {
        return t.Finish(State::Error, std::string("Не удалось прочитать: ") + e.what());
    }
    if (src.files.empty() && src.dirs.empty()) return t.Finish(State::Error, "Нечего отправлять");
    t.SetTotals(src.Total(), src.files.size());

    Hello h;
    h.id = t.id;
    h.sender = name_;
    for (const SourceFile& f : src.files) h.files.push_back({f.rel, f.size});
    h.dirs = src.dirs;
    const std::string hello = EncodeHello(h);
    if (hello.size() > kMaxHeader) return t.Finish(State::Error, "Слишком много файлов за один раз");

    std::string ip = peer.ip;
    uint16_t port = peer.port;
    double retryUntil = 0;
    while (true) {
        if (t.Cancelled()) return t.Finish(State::Cancelled, "Передача отменена");
        try {
            Session(t, ip, port, hello, src, retryUntil);
            std::string msg = "Отправлено: " + FilesWord(t.Count()) + ", " + FormatBytes((double)t.Total());
            if (src.skipped) msg += " (пропущено недоступных: " + std::to_string(src.skipped) + ")";
            return t.Finish(State::Done, msg);
        } catch (const TransferCancelled& e) {
            return t.Finish(State::Cancelled, e.what());
        } catch (const FatalError& e) {
            return t.Finish(State::Error, e.what());
        } catch (const std::exception& e) {  // connection problems: reconnect
            if (t.Cancelled()) continue;
            if (!t.connectedOnce) {
                if (t.GetState() == State::Waiting) return t.Finish(State::Error, "Получатель не ответил");
                return t.Finish(State::Error, std::string("Не удалось подключиться: ") + e.what());
            }
            const double now = NowSeconds();
            if (retryUntil == 0) retryUntil = now + kReconnectWindowSec;
            if (now > retryUntil) return t.Finish(State::Error, "Связь не восстановилась за 10 минут");
            t.SetState(State::Reconnecting, "Связь потеряна — переподключаюсь…");
            if (resolve_)
                if (std::optional<Peer> fresh = resolve_(peer.id)) {  // the IP may have changed
                    ip = fresh->ip;
                    port = fresh->port;
                }
            t.WaitFor(kReconnectDelaySec, [&] { return t.Cancelled() || stopping_.load(); });
        }
    }
}

void Sender::Check(const Transfer& t, const LinkState& ls) {
    if (t.Cancelled()) throw TransferCancelled("Передача отменена");
    if (ls.remoteCancel) throw TransferCancelled("Получатель отменил передачу");
    if (ls.hasError) {
        std::lock_guard lk(ls.mu);
        throw FatalError("Ошибка у получателя: " + ls.error);
    }
    if (ls.dead) throw NetError("связь прервана");
}

void Sender::ReadReplies(Transfer& t, Connection& conn, LinkState& ls) {
    try {
        while (!ls.stopReader) {
            if (!conn.WaitReadable(200)) continue;
            FrameIn f = conn.Recv(kIoTimeoutSec * 1000, 64 * 1024);
            switch (f.type) {
                case Frame::Pause: t.SetPaused(true); break;
                case Frame::Resume: t.SetPaused(false); break;
                case Frame::Cancel:
                    ls.remoteCancel = true;
                    t.Wake();
                    return;
                case Frame::Error: {
                    std::lock_guard lk(ls.mu);
                    ls.error = f.payload.empty() ? "неизвестная ошибка" : f.payload;
                    ls.hasError = true;
                    t.Wake();
                    return;
                }
                case Frame::Ack:
                    ls.acked = true;
                    t.Wake();
                    return;
                default: break;
            }
        }
    } catch (const std::exception&) {
        ls.dead = true;
        t.Wake();
    }
}

void Sender::Session(OutgoingTransfer& t, const std::string& ip, uint16_t port, const std::string& hello, const SourceSet& src,
                     double& retryUntil) {
    auto conn = std::make_shared<Connection>(Socket::ConnectTcp(ip, port, 5000));
    LinkState ls;
    std::thread reader;
    struct Cleanup {
        Transfer& t;
        Connection& conn;
        LinkState& ls;
        std::thread& reader;
        ~Cleanup() {
            t.Detach();
            ls.stopReader = true;
            conn.Kick();
            if (reader.joinable()) reader.join();
        }
    } cleanup{t, *conn, ls, reader};

    conn->Send(Frame::Hello, hello);
    t.Attach(conn);
    if (!t.connectedOnce) t.SetState(State::Waiting, "Ждём подтверждения на «" + t.peer + "»…");

    // The receiver may think for up to kConfirmTimeoutSec: wait in slices so that Cancel works.
    const double deadline = NowSeconds() + kConfirmTimeoutSec + 10;
    while (!conn->WaitReadable(300)) {
        if (t.Cancelled()) throw TransferCancelled("Передача отменена");
        if (NowSeconds() > deadline) throw NetError("получатель не ответил", true);
    }
    FrameIn f = conn->Recv(kIoTimeoutSec * 1000, kMaxHeader);
    if (f.type != Frame::Reply) throw ProtocolError("неожиданный ответ");
    const Reply rep = DecodeReply(f.payload);
    switch (rep.status) {
        case ReplyStatus::Complete: return;  // everything was received before the drop
        case ReplyStatus::Rejected: throw FatalError(UpperFirst(rep.reason.empty() ? "получатель отклонил передачу" : rep.reason));
        case ReplyStatus::Retry: throw NetError(rep.reason);
        case ReplyStatus::Cancelled: throw TransferCancelled("Получатель отменил передачу");
        case ReplyStatus::Ok: break;
    }
    if (rep.offsets.size() != src.files.size()) throw FatalError("Несовместимый ответ получателя");
    t.connectedOnce = true;
    retryUntil = 0;
    if (rep.paused) t.SetPaused(true);
    uint64_t done = 0;
    for (size_t i = 0; i < src.files.size(); ++i) done += std::min(rep.offsets[i], src.files[i].size);
    t.SetDone(done);
    t.SetState(State::Active);

    reader = std::thread([&] { ReadReplies(t, *conn, ls); });
    if (t.Paused()) conn->Send(Frame::Pause);

    for (size_t i = 0; i < src.files.size(); ++i)
        if (!rep.done[i]) SendFile(t, *conn, ls, (uint32_t)i, src.files[i], std::min(rep.offsets[i], src.files[i].size));

    Check(t, ls);
    conn->Send(Frame::End);
    const double ackDeadline = NowSeconds() + kIoTimeoutSec * 2;
    while (!ls.acked) {
        Check(t, ls);
        if (NowSeconds() > ackDeadline) throw NetError("нет подтверждения получения", true);
        t.WaitFor(0.3, [&] { return ls.acked || ls.dead || ls.remoteCancel || ls.hasError || t.Cancelled(); });
    }
}

void Sender::SendFile(OutgoingTransfer& t, Connection& conn, LinkState& ls, uint32_t index, const SourceFile& f, uint64_t offset) {
    Check(t, ls);
    conn.Send(Frame::File, EncodeFileStart(index, offset));
    InFile in(f.path);
    if (!in.Ok() || !in.Seek(offset)) throw FatalError("Не удалось открыть " + f.rel + ": " + LastErrorText());
    std::vector<char> buf(kChunk);
    uint64_t left = f.size - offset;
    while (left > 0) {
        Check(t, ls);
        if (t.Paused()) {
            t.WaitFor(kHeartbeatSec, [&] { return !t.Paused() || t.Cancelled() || ls.dead || ls.remoteCancel || ls.hasError; });
            if (t.Paused()) conn.Send(Frame::Heartbeat);
            continue;
        }
        const long long n = in.Read(buf.data(), (size_t)std::min<uint64_t>(kChunk, left));
        if (n < 0) throw FatalError("Ошибка чтения " + f.rel + ": " + LastErrorText());
        if (n == 0) throw FatalError("Файл " + f.rel + " изменился во время отправки");
        conn.Send(Frame::Data, std::string_view(buf.data(), (size_t)n));
        left -= (uint64_t)n;
        t.Add((uint64_t)n);
        if (const double d = chunkDelay.load(); d > 0) Sleep((DWORD)(d * 1000));
    }
}

}  // namespace et

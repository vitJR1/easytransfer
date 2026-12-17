#include "transfer/receiver.h"

#include <windows.h>

#include "core/errors.h"
#include "core/util.h"

namespace fs = std::filesystem;

namespace et {
namespace {

std::string SysErrorText(DWORD code) {
    wchar_t* msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                   (LPWSTR)&msg, 0, nullptr);
    std::wstring text = msg ? msg : L"";
    LocalFree(msg);
    while (!text.empty() && (text.back() == L'\n' || text.back() == L'\r' || text.back() == L'.')) text.pop_back();
    return ToUtf8(text);
}

std::string Name(const fs::path& p) { return ToUtf8(p.filename().wstring()); }

// Writes the current file of a transfer into its .part and renames it when complete.
class FileWriter {
public:
    explicit FileWriter(IncomingTransfer& t) : t_(t) {}
    ~FileWriter() { Close(); }

    static uint64_t ExistingSize(const IncomingFile& f) {
        std::error_code ec;
        const uint64_t n = fs::file_size(f.part, ec);
        return ec ? 0 : std::min(n, f.size);
    }

    void Open(uint32_t index, uint64_t offset) {
        Close();
        if (index >= t_.files.size()) throw ProtocolError("некорректный номер файла");
        IncomingFile& f = t_.files[index];
        if (f.completed || offset > f.size) throw ProtocolError("некорректное начало файла");
        std::error_code ec;
        fs::create_directories(f.target.parent_path(), ec);
        h_ = CreateFileW(f.part.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        LARGE_INTEGER li;
        li.QuadPart = (LONGLONG)offset;
        if (h_ == INVALID_HANDLE_VALUE || !SetFilePointerEx(h_, li, nullptr, FILE_BEGIN) || !SetEndOfFile(h_))
            throw StorageError("не удалось создать " + Name(f.target) + ": " + SysErrorText(GetLastError()));
        file_ = &f;
        pos_ = offset;
        if (offset == f.size) Finalize();
    }

    void Write(const std::string& data) {
        if (!file_) throw ProtocolError("данные без файла");
        if (pos_ + data.size() > file_->size) throw ProtocolError("лишние данные");
        if (!t_.Cancelled()) {
            DWORD written = 0;
            if (!WriteFile(h_, data.data(), (DWORD)data.size(), &written, nullptr) || written != data.size())
                throw StorageError("ошибка записи: " + SysErrorText(GetLastError()));
        }
        pos_ += data.size();
        t_.Add(data.size());
        if (pos_ == file_->size) Finalize();
    }

    void Close() {
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
        h_ = INVALID_HANDLE_VALUE;
        file_ = nullptr;
    }

private:
    void Finalize() {
        IncomingFile* f = file_;
        Close();
        if (t_.Cancelled()) return;
        if (!MoveFileExW(f->part.c_str(), f->target.c_str(), MOVEFILE_REPLACE_EXISTING))
            throw StorageError("не удалось сохранить " + Name(f->target) + ": " + SysErrorText(GetLastError()));
        f->completed = true;
    }

    IncomingTransfer& t_;
    HANDLE h_ = INVALID_HANDLE_VALUE;
    IncomingFile* file_ = nullptr;
    uint64_t pos_ = 0;
};

}  // namespace

Receiver::Receiver(AskFn ask, std::function<void(std::shared_ptr<Transfer>)> onNew, std::function<void()> onChange)
    : ask_(std::move(ask)), onNew_(std::move(onNew)), onChange_(std::move(onChange)) {}

Receiver::~Receiver() { Stop(); }

void Receiver::Start(uint16_t port) {
    listen_ = Socket::ListenTcp(port);
    port_ = listen_.LocalPort();
    stop_ = false;
    acceptThread_ = std::thread([this] { AcceptLoop(); });
}

void Receiver::Stop() {
    stop_ = true;
    if (acceptThread_.joinable()) acceptThread_.join();
    listen_.Close();
    {
        std::lock_guard lk(mu_);
        for (auto& w : live_)
            if (auto c = w.lock()) c->Kick();
        live_.clear();
    }
    handlers_.JoinAll();
}

void Receiver::SetSaveDir(fs::path dir) {
    std::lock_guard lk(mu_);
    saveDir_ = std::move(dir);
}

fs::path Receiver::SaveDir() const {
    std::lock_guard lk(mu_);
    return saveDir_;
}

void Receiver::AcceptLoop() {
    while (!stop_) {
        try {
            std::string ip;
            Socket s = listen_.Accept(300, &ip);
            if (s.Valid()) handlers_.Spawn([this, s = std::move(s), ip]() mutable { Handle(std::move(s), ip); });
        } catch (const std::exception&) {
            Sleep(100);
        }
        if (NowSeconds() - lastMaintenance_ > 10) {
            lastMaintenance_ = NowSeconds();
            Maintenance();
        }
    }
}

// Partial files are removed if the sender does not come back; finished sessions are forgotten.
void Receiver::Maintenance() {
    const double now = NowSeconds();
    std::vector<std::shared_ptr<IncomingTransfer>> all;
    {
        std::lock_guard lk(mu_);
        for (auto& [id, t] : sessions_) all.push_back(t);
        std::erase_if(live_, [](const std::weak_ptr<Connection>& w) { return w.expired(); });
    }
    for (auto& t : all) {
        if (t->GetState() == State::Interrupted && now - t->interruptedAt > kSessionTtlSec && t->io.try_lock()) {
            if (t->GetState() == State::Interrupted) {
                Discard(*t);
                t->Finish(State::Error, "Отправитель так и не переподключился — передача прервана");
            }
            t->io.unlock();
        }
        if (t->Finished() && now - t->FinishedAt() > kFinishedTtlSec) {
            std::lock_guard lk(mu_);
            sessions_.erase(t->id);
        }
    }
}

void Receiver::Reject(Connection& conn, ReplyStatus status, const std::string& reason) {
    Reply r;
    r.status = status;
    r.reason = reason;
    try {
        conn.Send(Frame::Reply, EncodeReply(r));
    } catch (const std::exception&) {
    }
}

void Receiver::Handle(Socket s, std::string ip) {
    auto conn = std::make_shared<Connection>(std::move(s));
    {
        std::lock_guard lk(mu_);
        live_.push_back(conn);
    }
    try {
        FrameIn f = conn->Recv(kIoTimeoutSec * 1000, kMaxHeader);
        if (f.type != Frame::Hello) return;
        const Hello hello = DecodeHello(f.payload);
        if (hello.version != kProtoVersion)
            return Reject(*conn, ReplyStatus::Rejected, "другая версия EasyTransfer — обновите программу на обоих компьютерах");

        std::shared_ptr<IncomingTransfer> t;
        {
            std::lock_guard lk(mu_);
            if (auto it = sessions_.find(hello.id); it != sessions_.end()) t = it->second;
        }
        if (!t) {  // a new transfer
            t = AcceptNew(*conn, ip, hello);
            if (!t) return;
        } else if (t->Finished()) {  // a retry after the end
            if (t->GetState() == State::Done) {
                Reply r;
                r.status = ReplyStatus::Complete;
                return conn->Send(Frame::Reply, EncodeReply(r));
            }
            return Reject(*conn, t->GetState() == State::Cancelled ? ReplyStatus::Cancelled : ReplyStatus::Rejected,
                          "передача уже завершилась с ошибкой");
        }

        // Reconnect: drop the old connection and wait until its thread has closed the file.
        if (auto old = t->Link()) old->Kick();
        if (!t->io.try_lock_for(std::chrono::seconds(20)))
            return Reject(*conn, ReplyStatus::Retry, "предыдущее соединение ещё не закрыто");
        std::unique_lock io(t->io, std::adopt_lock);
        Receive(*t, conn);
    } catch (const std::exception&) {
    }
}

std::shared_ptr<IncomingTransfer> Receiver::AcceptNew(Connection& conn, const std::string& ip, const Hello& hello) {
    if (!receiving) {
        Reject(conn, ReplyStatus::Rejected, "на компьютере получателя выключен приём");
        return nullptr;
    }
    Plan plan;
    try {
        plan = MakePlan(hello);
    } catch (const std::exception& e) {
        Reject(conn, ReplyStatus::Rejected, std::string("некорректный список файлов: ") + e.what());
        return nullptr;
    }
    std::string sender = hello.sender.substr(0, 100);
    try {
        FromUtf8(sender);
    } catch (const std::exception&) {
        sender.clear();
    }
    if (sender.empty()) sender = ip;
    if (!ask_ || !ask_(sender, plan)) {
        Reject(conn, ReplyStatus::Rejected, "получатель отклонил передачу");
        return nullptr;
    }
    try {
        return CreateSession(hello.id, sender, plan);
    } catch (const std::exception& e) {
        Reject(conn, ReplyStatus::Rejected, std::string("получатель не может сохранить файлы: ") + e.what());
        return nullptr;
    }
}

std::shared_ptr<IncomingTransfer> Receiver::CreateSession(const std::string& id, const std::string& sender, const Plan& plan) {
    const fs::path base = SaveDir();
    std::vector<fs::path> createdDirs;
    std::map<std::string, std::string> mapping;  // top name from the sender -> name on disk
    {
        // Reserve names right away so that a parallel transfer cannot take them.
        std::lock_guard lk(mu_);
        fs::create_directories(base);
        try {
            for (const TopItem& top : plan.tops) {
                const std::string name = UniqueName(base, top.name, top.isDir);
                if (top.isDir) {
                    fs::create_directory(base / FromUtf8(name));
                    createdDirs.push_back(base / FromUtf8(name));
                } else {
                    const fs::path placeholder = base / (FromUtf8(name) + L".part");
                    HANDLE h = CreateFileW(placeholder.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
                    if (h == INVALID_HANDLE_VALUE) throw StorageError(SysErrorText(GetLastError()));
                    CloseHandle(h);
                }
                mapping[top.name] = name;
            }
        } catch (...) {
            std::error_code ec;
            for (const fs::path& d : createdDirs) fs::remove(d, ec);
            for (const TopItem& top : plan.tops)
                if (!top.isDir && mapping.count(top.name)) fs::remove(base / (FromUtf8(mapping[top.name]) + L".part"), ec);
            throw;
        }
    }

    std::string title = plan.tops.size() == 1 ? mapping[plan.tops[0].name] : ObjectsWord(plan.tops.size());
    auto t = std::make_shared<IncomingTransfer>(id, sender, title);
    for (const PlannedFile& pf : plan.files) {
        IncomingFile f;
        f.target = JoinParts(base / FromUtf8(mapping[pf.parts[0]]), pf.parts, 1);
        f.part = f.target;
        f.part += L".part";
        f.size = pf.size;
        t->files.push_back(std::move(f));
    }
    for (const auto& parts : plan.dirs) {
        std::error_code ec;
        fs::create_directories(JoinParts(base / FromUtf8(mapping[parts[0]]), parts, 1), ec);
    }
    t->createdDirs = createdDirs;
    t->SetTotals(plan.Total(), plan.files.size());
    t->SetIsFolder(plan.IsFolder());
    t->SetFolder(plan.tops.size() == 1 && !createdDirs.empty() ? createdDirs[0] : base);
    t->onChange = onChange_;
    t->onCancel = [this](Transfer& tr) { OnCancel(static_cast<IncomingTransfer&>(tr)); };
    {
        std::lock_guard lk(mu_);
        sessions_[id] = t;
    }
    if (onNew_) onNew_(t);
    return t;
}

void Receiver::OnCancel(IncomingTransfer& t) {
    // No connection (it dropped): clean up now. Otherwise the receiving thread does it.
    if (t.io.try_lock()) {
        if (!t.Finished()) {
            Discard(t);
            t.Finish(State::Cancelled, "Передача отменена");
        }
        t.io.unlock();
    }
}

void Receiver::Discard(IncomingTransfer& t) {
    std::error_code ec;
    for (const IncomingFile& f : t.files)
        if (!f.completed) fs::remove(f.part, ec);
    // Remove the folders of this transfer that stayed empty (deepest first).
    for (const fs::path& d : t.createdDirs) {
        std::vector<fs::path> dirs;
        for (fs::recursive_directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_directory(ec)) dirs.push_back(it->path());
        std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) { return a.native().size() > b.native().size(); });
        for (const fs::path& p : dirs) fs::remove(p, ec);  // fails (keeps) when not empty
        fs::remove(d, ec);
    }
}

void Receiver::Receive(IncomingTransfer& t, const std::shared_ptr<Connection>& conn) {
    FileWriter writer(t);
    try {
        Reply rep;
        uint64_t have = 0;
        for (const IncomingFile& f : t.files) {
            const uint64_t off = f.completed ? f.size : FileWriter::ExistingSize(f);
            rep.offsets.push_back(off);
            rep.done.push_back(f.completed ? 1 : 0);
            have += off;
        }
        rep.paused = t.Paused();
        t.SetDone(have);
        conn->Send(Frame::Reply, EncodeReply(rep));
        t.Attach(conn);
        t.SetState(State::Active);
        if (t.Cancelled()) conn->Send(Frame::Cancel);

        while (true) {
            FrameIn f = conn->Recv(kIoTimeoutSec * 1000);
            switch (f.type) {
                case Frame::Data: writer.Write(f.payload); break;
                case Frame::File: {
                    uint32_t index;
                    uint64_t offset;
                    DecodeFileStart(f.payload, index, offset);
                    writer.Open(index, offset);
                    break;
                }
                case Frame::Pause: t.SetPaused(true); break;
                case Frame::Resume: t.SetPaused(false); break;
                case Frame::Heartbeat: break;
                case Frame::Cancel: throw TransferCancelled("Отправитель отменил передачу");
                case Frame::End: {
                    if (t.Cancelled()) throw TransferCancelled("Передача отменена");
                    for (const IncomingFile& file : t.files)
                        if (!file.completed) throw ProtocolError("передача завершилась не полностью");
                    conn->Send(Frame::Ack);
                    t.Detach();
                    t.Finish(State::Done, "Получено: " + FilesWord(t.Count()) + ", " + FormatBytes((double)t.Total()));
                    return;
                }
                default: throw ProtocolError("неожиданный кадр");
            }
        }
    } catch (const TransferCancelled& e) {
        writer.Close();
        t.Detach();
        Discard(t);
        t.Finish(State::Cancelled, e.what());
    } catch (const StorageError& e) {
        writer.Close();
        try {
            conn->Send(Frame::Error, e.what());
        } catch (const std::exception&) {
        }
        t.Detach();
        Discard(t);
        t.Finish(State::Error, UpperFirst(e.what()));
    } catch (const std::exception&) {  // the connection dropped or the sender misbehaved
        writer.Close();
        t.Detach();
        if (t.Cancelled()) {
            Discard(t);
            t.Finish(State::Cancelled, "Передача отменена");
        } else if (!t.Finished()) {
            t.interruptedAt = NowSeconds();
            t.SetState(State::Interrupted, "Связь прервана — ждём, когда отправитель переподключится");
        }
    }
}

}  // namespace et

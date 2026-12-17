// Integration tests: two TransferService instances on localhost.
#include <windows.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <thread>

#include "check.h"
#include "core/errors.h"
#include "core/util.h"
#include "transfer/service.h"

namespace fs = std::filesystem;
using namespace et;

namespace {

uint16_t FreePort() {
    Socket s = Socket::ListenTcp(0);
    return s.LocalPort();
}

template <class Pred>
bool WaitUntil(Pred pred, double timeout = 20) {
    const double end = NowSeconds() + timeout;
    while (NowSeconds() < end) {
        if (pred()) return true;
        Sleep(20);
    }
    return false;
}

void WriteFile(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << data;
}

std::string ReadFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

std::string RandomBytes(size_t n) {
    std::mt19937_64 rng(n);
    std::string s(n, '\0');
    for (size_t i = 0; i < n; i += 8) {
        const uint64_t v = rng();
        memcpy(&s[i], &v, std::min<size_t>(8, n - i));
    }
    return s;
}

std::vector<fs::path> Parts(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == L".part") out.push_back(it->path());
    return out;
}

// Records every state a transfer goes through (polls fast in the background).
struct StateRecorder {
    std::shared_ptr<Transfer> t;
    std::mutex mu;
    std::vector<State> states;
    std::atomic<bool> stop{false};
    std::thread th;
    explicit StateRecorder(std::shared_ptr<Transfer> tr) : t(std::move(tr)) {
        th = std::thread([this] {
            while (!stop) {
                const State s = t->GetState();
                {
                    std::lock_guard lk(mu);
                    if (states.empty() || states.back() != s) states.push_back(s);
                }
                Sleep(1);
            }
        });
    }
    ~StateRecorder() {
        stop = true;
        th.join();
    }
    bool Saw(State s) {
        std::lock_guard lk(mu);
        return std::find(states.begin(), states.end(), s) != states.end();
    }
};

class Fixture {
public:
    fs::path dir, out, tree, big;
    std::atomic<int> answer{1};  // 1 accept, 0 decline
    std::function<bool()> askHook;
    std::mutex mu;
    std::vector<std::shared_ptr<Transfer>> incoming;
    std::unique_ptr<TransferService> recv, send;
    Peer peer;

    Fixture() {
        dir = fs::temp_directory_path() / FromUtf8("et-it-" + NewId());
        out = dir / L"out";
        Settings rs;
        rs.transferPort = FreePort();
        rs.saveDir = out;
        rs.discovery = false;
        rs.receiving = true;
        recv = std::make_unique<TransferService>(rs, TransferService::Callbacks{
            [this](const std::string&, const Plan&) { return askHook ? askHook() : answer.load() == 1; },
            [this](std::shared_ptr<Transfer> t) {
                std::lock_guard lk(mu);
                incoming.push_back(t);
            },
            nullptr});
        Settings ss;
        ss.transferPort = FreePort();
        ss.saveDir = dir / L"unused";
        ss.discovery = false;
        send = std::make_unique<TransferService>(ss, TransferService::Callbacks{nullptr, nullptr, nullptr});
        recv->Start();
        send->Start();
        peer = Peer{"r", "R", "127.0.0.1", rs.transferPort, true, NowSeconds()};

        tree = dir / L"src" / L"Фото 2024";
        fs::create_directories(tree / L"sub" / L"deep");
        fs::create_directories(tree / L"empty");
        WriteFile(tree / L"a.bin", RandomBytes(1'500'000));
        WriteFile(tree / L"sub" / L"b.txt", "привет");
        WriteFile(tree / L"sub" / L"deep" / L"zero.dat", "");
        big = dir / L"src" / L"big.bin";
        WriteFile(big, RandomBytes(30'000'000));
    }

    ~Fixture() {
        send->SetChunkDelay(0);
        send->Stop();
        recv->Stop();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    std::shared_ptr<Transfer> LastIncoming() {
        std::lock_guard lk(mu);
        return incoming.empty() ? nullptr : incoming.back();
    }

    // Starts a slowed-down transfer and waits until it has moved 1 MB.
    std::pair<std::shared_ptr<Transfer>, std::shared_ptr<Transfer>> StartSlow(std::vector<fs::path> paths, double delay = 0.02) {
        send->SetChunkDelay(delay);
        auto t = send->Send(peer, std::move(paths));
        CHECK(WaitUntil([&] { return t->DoneBytes() > 1'000'000; }));
        auto rt = LastIncoming();
        CHECK(rt != nullptr);
        return {t, rt};
    }
};

bool SameFile(const fs::path& a, const fs::path& b) { return ReadFile(a) == ReadFile(b); }

}  // namespace

TEST(transfer_folder_roundtrip) {
    Fixture f;
    auto t = f.send->Send(f.peer, {f.tree});
    CHECK(WaitUntil([&] { return t->Finished(); }));
    CHECK_MSG(t->GetState() == State::Done, t->Message());
    const fs::path dst = f.out / L"Фото 2024";
    for (const wchar_t* rel : {L"a.bin", L"sub/b.txt", L"sub/deep/zero.dat"}) CHECK(SameFile(f.tree / rel, dst / rel));
    CHECK(fs::is_directory(dst / L"empty"));
    CHECK(WaitUntil([&] { return f.LastIncoming() && f.LastIncoming()->GetState() == State::Done; }, 5));
}

TEST(transfer_same_name_gets_suffix) {
    Fixture f;
    for (int i = 0; i < 2; ++i) {
        auto t = f.send->Send(f.peer, {f.tree, f.big});
        CHECK(WaitUntil([&] { return t->Finished(); }, 60));
        CHECK_MSG(t->GetState() == State::Done, t->Message());
    }
    CHECK(fs::exists(f.out / L"Фото 2024 (1)" / L"sub" / L"b.txt"));
    CHECK(fs::exists(f.out / L"big (1).bin"));
}

TEST(transfer_rejected_when_receiving_off) {
    Fixture f;
    f.recv->SetReceiving(false);
    auto t = f.send->Send(f.peer, {f.big});
    CHECK(WaitUntil([&] { return t->Finished(); }));
    CHECK(t->GetState() == State::Error);
    CHECK_MSG(t->Message().find("выключен") != std::string::npos, t->Message());
}

TEST(transfer_declined_by_user) {
    Fixture f;
    f.answer = 0;
    auto t = f.send->Send(f.peer, {f.big});
    CHECK(WaitUntil([&] { return t->Finished(); }));
    CHECK(t->GetState() == State::Error);
    CHECK_MSG(t->Message().find("отклонил") != std::string::npos, t->Message());
    CHECK(!fs::exists(f.out) || fs::is_empty(f.out));
}

TEST(transfer_pause_resume_both_sides) {
    Fixture f;
    auto [t, rt] = f.StartSlow({f.big});
    t->Pause();
    Sleep(400);
    uint64_t b = t->DoneBytes();
    Sleep(1000);
    CHECK_MSG(t->DoneBytes() == b, "data flows while paused");
    CHECK_MSG(rt->Paused(), "receiver does not see the pause");
    t->Resume();
    CHECK(WaitUntil([&] { return t->DoneBytes() > b + 500'000; }));
    CHECK(!rt->Paused());

    rt->Pause();
    Sleep(400);
    b = t->DoneBytes();
    Sleep(1000);
    CHECK_MSG(t->DoneBytes() == b, "receiver pause did not stop the sender");
    CHECK(t->Paused());
    rt->Resume();
    f.send->SetChunkDelay(0);
    CHECK(WaitUntil([&] { return t->Finished(); }, 60));
    CHECK_MSG(t->GetState() == State::Done, t->Message());
    CHECK(SameFile(f.big, f.out / L"big.bin"));
}

namespace {
void CheckResumeAfter(bool receiverSide) {
    Fixture f;
    auto [t, rt] = f.StartSlow({f.big});
    StateRecorder rec(t);
    const uint64_t before = rt->DoneBytes();
    auto link = receiverSide ? rt->Link() : t->Link();
    CHECK(link != nullptr);
    link->Kick();  // the connection drops
    CHECK(WaitUntil([&] { return rec.Saw(State::Reconnecting); }, 40));
    CHECK(WaitUntil([&] { return t->GetState() == State::Active && t->DoneBytes() > before; }, 20));
    CHECK_MSG(t->DoneBytes() + 2'000'000 > before, "resume did not start from the last byte");
    f.send->SetChunkDelay(0);
    CHECK(WaitUntil([&] { return t->Finished(); }, 60));
    CHECK_MSG(t->GetState() == State::Done, t->Message());
    CHECK(WaitUntil([&] { return rt->GetState() == State::Done; }, 5));
    CHECK(SameFile(f.big, f.out / L"big.bin"));
    CHECK(Parts(f.out).empty());
}
}  // namespace

TEST(transfer_resume_after_receiver_side_drop) { CheckResumeAfter(true); }
TEST(transfer_resume_after_sender_side_drop) { CheckResumeAfter(false); }

TEST(transfer_cancel_by_receiver) {
    Fixture f;
    auto [t, rt] = f.StartSlow({f.big});
    rt->Cancel();
    CHECK(WaitUntil([&] { return t->Finished() && rt->Finished(); }));
    CHECK(t->GetState() == State::Cancelled && rt->GetState() == State::Cancelled);
    CHECK_MSG(t->Message().find("Получатель") != std::string::npos, t->Message());
    CHECK(Parts(f.out).empty());
    CHECK(!fs::exists(f.out / L"big.bin"));
}

TEST(transfer_cancel_by_sender_cleans_folder) {
    Fixture f;
    auto [t, rt] = f.StartSlow({f.dir / L"src"});
    t->Cancel();
    CHECK(WaitUntil([&] { return t->Finished() && rt->Finished(); }));
    CHECK(t->GetState() == State::Cancelled && rt->GetState() == State::Cancelled);
    CHECK_MSG(rt->Message().find("Отправитель") != std::string::npos, rt->Message());
    CHECK(Parts(f.out).empty());
}

TEST(transfer_cancel_while_waiting_for_confirmation) {
    Fixture f;
    std::atomic<bool> release{false};
    f.askHook = [&] {
        WaitUntil([&] { return release.load(); }, 5);
        return false;
    };
    auto t = f.send->Send(f.peer, {f.big});
    CHECK(WaitUntil([&] { return t->GetState() == State::Waiting; }));
    t->Cancel();
    CHECK(WaitUntil([&] { return t->Finished(); }, 3));
    CHECK(t->GetState() == State::Cancelled);
    release = true;
}

TEST(transfer_malicious_paths_rejected) {
    Fixture f;
    int i = 0;
    for (const char* bad : {"../evil.txt", "a/../../evil.txt", "/abs.txt"}) {
        Connection c(Socket::ConnectTcp("127.0.0.1", f.peer.port, 2000));
        Hello h;
        h.id = "x" + std::to_string(i++);
        h.sender = "evil";
        h.files = {{bad, 1}};
        c.Send(Frame::Hello, EncodeHello(h));
        const FrameIn r = c.Recv(5000, kMaxHeader);
        CHECK(r.type == Frame::Reply);
        CHECK_MSG(DecodeReply(r.payload).status == ReplyStatus::Rejected, bad);
    }
    std::error_code ec;
    for (fs::recursive_directory_iterator it(f.dir, ec), end; !ec && it != end; it.increment(ec))
        CHECK(it->path().filename() != L"evil.txt");
}

TEST(transfer_old_protocol_rejected) {
    Fixture f;
    Connection c(Socket::ConnectTcp("127.0.0.1", f.peer.port, 2000));
    Hello h;
    h.version = 2;
    c.Send(Frame::Hello, EncodeHello(h));
    const Reply r = DecodeReply(c.Recv(5000, kMaxHeader).payload);
    CHECK(r.status == ReplyStatus::Rejected);
    CHECK_MSG(r.reason.find("версия") != std::string::npos, r.reason);
}

TEST(transfer_second_instance_cannot_take_port) {
    Fixture f;
    Settings s;
    s.transferPort = f.peer.port;
    s.discovery = false;
    TransferService other(s, {});
    CHECK_THROWS(other.Start());
}

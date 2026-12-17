#include <thread>

#include "check.h"
#include "core/errors.h"
#include "core/util.h"
#include "net/protocol.h"

using namespace et;

namespace {

// A connected pair of TCP sockets on localhost.
struct Pair {
    std::shared_ptr<Connection> a, b;
    Pair() {
        Socket l = Socket::ListenTcp(0);
        const uint16_t port = l.LocalPort();
        Socket client;
        std::thread th([&] { client = Socket::ConnectTcp("127.0.0.1", port, 2000); });
        Socket server = l.Accept(2000);
        th.join();
        a = std::make_shared<Connection>(std::move(client));
        b = std::make_shared<Connection>(std::move(server));
    }
};

}  // namespace

TEST(hello_roundtrip) {
    Hello h;
    h.id = "abc";
    h.sender = "ПК-1";
    h.files = {{"Фото/a.jpg", 123}, {"b", 0}};
    h.dirs = {"Фото", "Фото/пусто"};
    const Hello g = DecodeHello(EncodeHello(h));
    CHECK_EQ(g.version, kProtoVersion);
    CHECK_EQ(g.id, h.id);
    CHECK_EQ(g.sender, h.sender);
    CHECK_EQ(g.files.size(), 2u);
    CHECK_EQ(g.files[0].path, h.files[0].path);
    CHECK_EQ(g.files[0].size, 123u);
    CHECK(g.dirs == h.dirs);
}

TEST(hello_garbage_rejected) {
    CHECK_THROWS(DecodeHello("nope"));
    std::string s = EncodeHello(Hello{});
    s.resize(s.size() - 3);
    CHECK_THROWS(DecodeHello(s));
}

TEST(reply_roundtrip) {
    Reply r;
    r.status = ReplyStatus::Ok;
    r.paused = true;
    r.offsets = {10, 0, 1ull << 40};
    r.done = {1, 0, 0};
    const Reply g = DecodeReply(EncodeReply(r));
    CHECK(g.status == ReplyStatus::Ok && g.paused);
    CHECK(g.offsets == r.offsets);
    CHECK(g.done == r.done);
}

TEST(frames_roundtrip) {
    Pair p;
    p.a->Send(Frame::Data, std::string(1000, 'x'));
    p.a->Send(Frame::Pause);
    FrameIn f = p.b->Recv(2000);
    CHECK(f.type == Frame::Data && f.payload == std::string(1000, 'x'));
    f = p.b->Recv(2000);
    CHECK(f.type == Frame::Pause && f.payload.empty());
}

TEST(frame_limits) {
    Pair p;
    p.a->Send(Frame::Data, std::string(100, 'x'));
    CHECK_THROWS(p.b->Recv(2000, 10));  // larger than allowed
}

TEST(recv_timeout_and_close) {
    Pair p;
    const double t0 = NowSeconds();
    bool timeout = false;
    try {
        p.b->Recv(300);
    } catch (const NetError& e) {
        timeout = e.timeout;
    }
    CHECK(timeout);
    CHECK(NowSeconds() - t0 < 2);
    p.a->Kick();
    CHECK_THROWS(p.b->Recv(2000));
}

TEST(kick_aborts_wait) {
    Pair p;
    std::thread th([&] {
        Sleep(200);
        p.b->Kick();
    });
    const double t0 = NowSeconds();
    CHECK_THROWS(p.b->Recv(10000));
    CHECK(NowSeconds() - t0 < 2);
    th.join();
}

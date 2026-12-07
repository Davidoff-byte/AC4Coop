// net/blob: a host offer reaches the guest intact through a window that fills, restarts on a newer offer, and refuses
// bad sources and corrupt streams.
#include "test.h"
#include "../net/blob.h"

#include <cstring>
#include <deque>
#include <vector>

using namespace v2::net;

namespace {
std::deque<Event> g_wire;   // host -> guest (peer 1), in order
int g_window = 0;           // events the "window" takes per pump
bool Post(uint8_t peer, const Event& e) {
    if (peer != 1 || g_window <= 0) return false;
    --g_window; g_wire.push_back(e); return true;
}
// Deliver everything on the wire as from the host (peer 0); count completions.
int Deliver(int* bad = nullptr) {
    int done = 0;
    while (!g_wire.empty()) {
        uint8_t c = 0;
        const blob::In r = blob::OnEvent(0, g_wire.front(), &c);
        if (r == blob::In::kComplete) ++done;
        if (r == blob::In::kBad && bad) ++*bad;
        g_wire.pop_front();
    }
    return done;
}
std::vector<uint8_t> Data(uint32_t n, unsigned seed) { Rng r(seed); std::vector<uint8_t> v(n); for (auto& b : v) b = (uint8_t)r.Next(); return v; }
}  // namespace

TEST(blob_crc32_known_vector) {
    const char* s = "123456789";
    CHECK(blob::Crc32((const uint8_t*)s, 9) == 0xCBF43926u);
}

TEST(blob_stream_through_filling_window) {
    blob::ResetForTest(); g_wire.clear();
    const auto d = Data(50408, 7);
    const uint32_t v = blob::Offer(blob::kChanSave, d.data(), (uint32_t)d.size(), 0);
    CHECK(v == 1);
    CHECK(blob::Offer(blob::kChanSave, d.data(), (uint32_t)d.size(), 0) == 1);   // same bytes: same version
    int done = 0, pumps = 0;
    while (!done && pumps < 10000) { g_window = 37; blob::Pump(&Post, 0x3u, 0); done += Deliver(); ++pumps; }
    CHECK(done == 1);
    std::vector<uint8_t> out; blob::Got g;
    CHECK(blob::CopyLatest(blob::kChanSave, out, g));
    CHECK(out == d);
    CHECK(g.version == 1 && g.size == d.size() && g.from == 0);
    CHECK(!blob::Receiving(blob::kChanSave));
    const blob::Stats s = blob::GetStats();
    CHECK(s.sentBegins == 1 && s.sentEnds == 1 && s.recvComplete == 1 && s.recvBad == 0);
    CHECK(s.sentChunks == (d.size() + blob::kChunkData - 1) / blob::kChunkData);
    g_window = 100; blob::Pump(&Post, 0x3u, 0);   // nothing left to send
    CHECK(g_wire.empty());
}

TEST(blob_newer_offer_restarts_and_rejoin_resends) {
    blob::ResetForTest(); g_wire.clear();
    const auto a = Data(5000, 1), b = Data(7000, 2);
    blob::Offer(blob::kChanSave, a.data(), (uint32_t)a.size(), 0);
    g_window = 20; blob::Pump(&Post, 0x2u, 0); Deliver();             // part of a
    CHECK(blob::Receiving(blob::kChanSave));
    CHECK(blob::Offer(blob::kChanSave, b.data(), (uint32_t)b.size(), 3) == 2);
    int done = 0;
    for (int i = 0; i < 1000 && !done; ++i) { g_window = 50; blob::Pump(&Post, 0x2u, 0); done += Deliver(); }
    std::vector<uint8_t> out; blob::Got g;
    CHECK(done == 1 && blob::CopyLatest(blob::kChanSave, out, g) && out == b && g.version == 2 && g.tag == 3);
    blob::OnPeer(1, true);                                              // a rejoin gets the newest again
    done = 0;
    for (int i = 0; i < 1000 && !done; ++i) { g_window = 50; blob::Pump(&Post, 0x2u, 0); done += Deliver(); }
    CHECK(done == 1);
}

TEST(blob_refuses_non_host_and_corruption) {
    blob::ResetForTest(); g_wire.clear();
    const auto a = Data(300, 9);
    blob::Offer(blob::kChanSave, a.data(), (uint32_t)a.size(), 0);
    g_window = 100; blob::Pump(&Post, 0x2u, 0);
    std::deque<Event> copy = g_wire;
    uint8_t c = 0;
    CHECK(blob::OnEvent(2, copy.front(), &c) == blob::In::kBad);        // not the host
    copy[1].data[10] ^= 0x55;                                           // flip a byte in the first chunk
    int bad = 0, done = 0;
    for (auto& e : copy) { const auto r = blob::OnEvent(0, e, &c); if (r == blob::In::kBad) ++bad; if (r == blob::In::kComplete) ++done; }
    blob::Got g;
    CHECK(done == 0 && bad == 1 && !blob::Latest(blob::kChanSave, g));  // the end's crc check refuses it
    Event other; other.type = 12;
    CHECK(blob::OnEvent(0, other, &c) == blob::In::kNotBlob);
    CHECK(blob::Offer(5, a.data(), 10, 0) == 0 && blob::Offer(blob::kChanSave, a.data(), 0, 0) == 0);
}

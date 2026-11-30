// STUN codec (v2/net/stun): the RFC 5769 sample through the parser self test, attribute handling, negatives, and the
// shared-socket routing rule (no v2 datagram may look like STUN).
#include "test.h"
#include "../net/codec.h"
#include "../net/stun.h"

#include <cstring>
#include <vector>

using namespace v2::net;

namespace {

const uint8_t kTid[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };

// A Binding response (type) for kTid with the given attributes (type, value) appended, padded to 4.
std::vector<uint8_t> Response(uint16_t type, std::initializer_list<std::pair<uint16_t, std::vector<uint8_t>>> attrs) {
    std::vector<uint8_t> m = { (uint8_t)(type >> 8), (uint8_t)type, 0, 0, 0x21, 0x12, 0xA4, 0x42 };
    m.insert(m.end(), kTid, kTid + 12);
    for (const auto& a : attrs) {
        m.push_back((uint8_t)(a.first >> 8)); m.push_back((uint8_t)a.first);
        m.push_back((uint8_t)(a.second.size() >> 8)); m.push_back((uint8_t)a.second.size());
        m.insert(m.end(), a.second.begin(), a.second.end());
        while (m.size() % 4) m.push_back(0);
    }
    const size_t len = m.size() - 20;
    m[2] = (uint8_t)(len >> 8); m[3] = (uint8_t)len;
    return m;
}

// IPv4 address attribute value; xored with the cookie for XOR-MAPPED-ADDRESS.
std::vector<uint8_t> Addr4(uint32_t ip, uint16_t port, bool xored) {
    if (xored) { ip ^= stun::kMagicCookie; port ^= (uint16_t)(stun::kMagicCookie >> 16); }
    return { 0, 1, (uint8_t)(port >> 8), (uint8_t)port, (uint8_t)(ip >> 24), (uint8_t)(ip >> 16), (uint8_t)(ip >> 8), (uint8_t)ip };
}

}  // namespace

TEST(stun_selftest_rfc5769) {
    char msg[160] = {};
    CHECK(stun::SelfTest(msg, sizeof(msg)));
    CHECK(strncmp(msg, "[Lobby] stun selftest: PASS", 27) == 0);
    std::printf("  %s\n", msg);
}

TEST(stun_request_shape) {
    uint8_t req[stun::kRequestBytes];
    stun::BuildRequest(req, kTid);
    const uint8_t head[8] = { 0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4, 0x42 };
    CHECK(memcmp(req, head, 8) == 0 && memcmp(req + 8, kTid, 12) == 0);
    CHECK(stun::LooksLikeStun(req, sizeof(req)));
    uint32_t ip = 0; uint16_t port = 0;
    CHECK(!stun::ParseResponse(req, sizeof(req), kTid, &ip, &port));   // a request is not an answer
}

TEST(stun_attributes) {
    uint32_t ip = 0; uint16_t port = 0;
    // XOR-MAPPED-ADDRESS (0x0020) after an unknown comprehension-optional attribute with odd length (padding).
    auto x = Response(0x0101, { { 0x8022, { 'a', 'b', 'c' } }, { 0x0020, Addr4(0xCB007107u, 47811, true) } });
    CHECK(stun::ParseResponse(x.data(), x.size(), kTid, &ip, &port) && ip == 0xCB007107u && port == 47811);
    // MAPPED-ADDRESS (0x0001) only: an RFC 3489 server.
    auto m = Response(0x0101, { { 0x0001, Addr4(0x0A000001u, 1234, false) } });
    CHECK(stun::ParseResponse(m.data(), m.size(), kTid, &ip, &port) && ip == 0x0A000001u && port == 1234);
    // Both: XOR wins, whatever the order.
    auto b = Response(0x0101, { { 0x0001, Addr4(0x0A000001u, 1234, false) }, { 0x0020, Addr4(0x08080808u, 3478, true) } });
    CHECK(stun::ParseResponse(b.data(), b.size(), kTid, &ip, &port) && ip == 0x08080808u && port == 3478);
}

TEST(stun_rejects) {
    uint32_t ip = 0xA5A5A5A5u; uint16_t port = 0x5A5A;
    auto ok = Response(0x0101, { { 0x0020, Addr4(0xCB007107u, 47811, true) } });
    auto err = Response(0x0111, { { 0x0020, Addr4(0xCB007107u, 47811, true) } });           // Binding Error Response
    CHECK(!stun::ParseResponse(err.data(), err.size(), kTid, &ip, &port));
    uint8_t other[12]; memcpy(other, kTid, 12); other[0] ^= 0x80;
    CHECK(!stun::ParseResponse(ok.data(), ok.size(), other, &ip, &port));                     // another transaction
    for (size_t n = 0; n < ok.size(); ++n) CHECK(!stun::ParseResponse(ok.data(), n, kTid, &ip, &port));   // every truncation
    auto v6 = Response(0x0101, { { 0x0020, { 0, 2, 0, 1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 } } });
    CHECK(!stun::ParseResponse(v6.data(), v6.size(), kTid, &ip, &port));                      // IPv6 only
    auto over = ok; over[22] = 0; over[23] = 0x40;                                             // attribute runs past the end
    CHECK(!stun::ParseResponse(over.data(), over.size(), kTid, &ip, &port));
    auto cookie = ok; cookie[7] ^= 1;
    CHECK(!stun::LooksLikeStun(cookie.data(), cookie.size()));
    CHECK(ip == 0xA5A5A5A5u && port == 0x5A5A);                                                // outputs untouched
    CHECK(!stun::LooksLikeStun(nullptr, 20));
}

TEST(stun_never_matches_v2_datagrams) {
    // The net thread routes by stun::LooksLikeStun before the v2 header: every v2 datagram must fail it. Every type,
    // every sender, a body of 0..64 bytes of noise (so length and cookie positions hold arbitrary bytes too).
    Rng rng(5389);
    int tried = 0, matched = 0;
    for (int type = 1; type <= 6; ++type)
        for (int sender = 0; sender < 256; sender += 17)
            for (int body = 0; body <= 64; body += 4) {
                uint8_t buf[kHeaderBytes + 64];
                Writer w(buf, sizeof(buf));
                Header h; h.type = (Type)type; h.sender = (uint8_t)sender; h.seq = rng.Next(); h.evAck = rng.Next();
                WriteHeader(w, h);
                for (int i = 0; i < body; ++i) w.U8((uint8_t)rng.Next());
                ++tried;
                if (stun::LooksLikeStun(buf, w.size())) ++matched;
            }
    CHECK(tried == 6 * 16 * 17 && matched == 0);
    // Negative control: the same check does see a STUN answer.
    auto ok = Response(0x0101, { { 0x0020, Addr4(0xCB007107u, 47811, true) } });
    CHECK(stun::LooksLikeStun(ok.data(), ok.size()));
}

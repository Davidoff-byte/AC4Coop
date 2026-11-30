// Lobby codes (v2/net/lobbycode): every vector of tools/testdata/lobby_codes.txt (through the generated header) and the
// negative controls. The same vectors drive the Python twin (py -3.14 tools\lobby_code.py --selftest).
#include "test.h"
#include "../net/lobbycode.h"
#include "../net/lobbycode_vectors.h"

#include <cstdio>
#include <cstring>

using namespace v2::net;

namespace {

uint32_t Ip(const char* s) {
    unsigned a = 0, b = 0, c = 0, d = 0;
    std::sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d);
    return (a << 24) | (b << 16) | (c << 8) | d;
}

const char kAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

// Every single-symbol substitution and adjacent swap (of two different symbols, across the dashes too) of `code`;
// returns how many decoded (must be 0).
int Mistypes(const char* code, int& subs, int& swaps) {
    char sym[13] = {}; int n = 0;
    for (const char* p = code; *p; ++p) if (*p != '-') sym[n++] = *p;
    int bad = 0; uint32_t ip; uint16_t port;
    for (int i = 0; i < 12; ++i) {
        for (int k = 0; k < 32; ++k) {
            if (kAlphabet[k] == sym[i]) continue;
            char t[13]; memcpy(t, sym, sizeof(t)); t[i] = kAlphabet[k];
            ++subs; if (lobbycode::Decode(t, &ip, &port)) ++bad;
        }
        if (i < 11 && sym[i] != sym[i + 1]) {
            char t[13]; memcpy(t, sym, sizeof(t)); t[i] = sym[i + 1]; t[i + 1] = sym[i];
            ++swaps; if (lobbycode::Decode(t, &ip, &port)) ++bad;
        }
    }
    return bad;
}

}  // namespace

TEST(lobbycode_crc_check_value) {
    const uint8_t check[] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
    CHECK(lobbycode::Crc16CcittFalse(check, sizeof(check)) == 0x29B1);
    const uint8_t off[] = { '1', '2', '3', '4', '5', '6', '7', '8', '8' };   // negative control: one byte changed
    CHECK(lobbycode::Crc16CcittFalse(off, sizeof(off)) != 0x29B1);
}

TEST(lobbycode_valid_vectors) {
    int n = 0;
    for (const auto& v : LobbyCodeVectors::kValid) {
        char code[lobbycode::kTextBytes] = {};
        CHECK(lobbycode::Encode(Ip(v.ip), v.port, code));
        CHECK(strcmp(code, v.code) == 0);
        uint32_t ip = 0; uint16_t port = 0;
        CHECK(lobbycode::Decode(v.code, &ip, &port));
        CHECK(ip == Ip(v.ip) && port == v.port);
        ++n;
    }
    CHECK(n == 5);
}

TEST(lobbycode_accept_vectors) {
    int n = 0;
    for (const auto& v : LobbyCodeVectors::kAccept) {
        uint32_t ip = 0; uint16_t port = 0;
        CHECK(lobbycode::Decode(v.text, &ip, &port));
        CHECK(ip == Ip(v.ip) && port == v.port);
        ++n;
    }
    CHECK(n == 2);
    // Crockford aliases: O -> 0, I and L -> 1 (any case). "FW00-00DT-Q7MB" = 127.0.0.1:47801.
    uint32_t ip = 0; uint16_t port = 0;
    CHECK(lobbycode::Decode("FWoO-O0DT-Q7MB", &ip, &port) && ip == 0x7F000001u && port == 47801);
    char code[lobbycode::kTextBytes];
    lobbycode::Encode(0x08421084u, 8456, code);   // 8.66.16.132:8456 = "1111-1111-13JV" (py tools\lobby_code.py encode)
    CHECK(strcmp(code, "1111-1111-13JV") == 0);
    char alias[lobbycode::kTextBytes]; memcpy(alias, code, sizeof(code));
    int ones = 0;
    for (char& c : alias) if (c == '1') { c = (ones++ & 1) ? 'l' : 'I'; }
    CHECK(ones == 9);
    CHECK(lobbycode::Decode(alias, &ip, &port) && ip == 0x08421084u && port == 8456);
}

TEST(lobbycode_reject_vectors) {
    int n = 0;
    for (const char* text : LobbyCodeVectors::kReject) {
        uint32_t ip = 0xA5A5A5A5u; uint16_t port = 0x5A5A;
        CHECK(!lobbycode::Decode(text, &ip, &port));
        CHECK(ip == 0xA5A5A5A5u && port == 0x5A5A);   // outputs untouched on failure
        ++n;
    }
    CHECK(n == 5);
    uint32_t ip; uint16_t port;
    CHECK(!lobbycode::Decode(nullptr, &ip, &port));
    CHECK(!lobbycode::Decode("SC07-21XT-Q5F7", nullptr, &port));
    CHECK(!lobbycode::Decode("SC07-21XT-Q5F7", &ip, nullptr));
    CHECK(!lobbycode::Decode("SC07_21XT_Q5F7", &ip, &port));   // a foreign separator is a foreign symbol
    CHECK(!lobbycode::Decode("192.168.1.20", &ip, &port));      // an address is not a code
    CHECK(lobbycode::Decode("  SC07-21XT-Q5F7  ", &ip, &port)); // spaces around are ignored
}

TEST(lobbycode_mistypes_rejected) {
    // Negative controls: every vector, then the Python twin's sweep size (300 random addresses).
    int subs = 0, swaps = 0, bad = 0;
    for (const auto& v : LobbyCodeVectors::kValid) bad += Mistypes(v.code, subs, swaps);
    CHECK(bad == 0);
    CHECK(subs == 5 * 12 * 31);
    Rng rng(20261201);
    int roundtrip = 0;
    for (int i = 0; i < 300; ++i) {
        const uint32_t ipIn = rng.Next(); const uint16_t portIn = (uint16_t)rng.Next();
        char code[lobbycode::kTextBytes]; lobbycode::Encode(ipIn, portIn, code);
        uint32_t ip = 0; uint16_t port = 0;
        if (lobbycode::Decode(code, &ip, &port) && ip == ipIn && port == portIn) ++roundtrip;
        bad += Mistypes(code, subs, swaps);
    }
    CHECK(roundtrip == 300);
    CHECK(bad == 0);
    CHECK(subs == 305 * 12 * 31);
    CHECK(swaps > 3000);
    std::printf("  lobbycode sweep: %d substitutions + %d swaps, %d decoded\n", subs, swaps, bad);
}

TEST(lobbycode_selftest) {
    char msg[160] = {};
    CHECK(lobbycode::SelfTest(msg, sizeof(msg)));
    CHECK(strncmp(msg, "[Lobby] code selftest: PASS n=12 ", 33) == 0);
    std::printf("  %s\n", msg);
}

TEST(lobbycode_address_class) {
    CHECK(lobbycode::AddressClass(0x08080808u) == 0);                                                // 8.8.8.8
    CHECK(lobbycode::AddressClass(0x0A000001u) == 1 && lobbycode::AddressClass(0xC0A80114u) == 1);   // 10/8, 192.168/16
    CHECK(lobbycode::AddressClass(0xAC100001u) == 1 && lobbycode::AddressClass(0xAC1FFFFFu) == 1);   // 172.16/12 ends
    CHECK(lobbycode::AddressClass(0xAC0F0001u) == 0 && lobbycode::AddressClass(0xAC200001u) == 0);   // just outside
    CHECK(lobbycode::AddressClass(0x64400001u) == 2 && lobbycode::AddressClass(0x647FFFFFu) == 2);   // 100.64/10 ends
    CHECK(lobbycode::AddressClass(0x643F0001u) == 0 && lobbycode::AddressClass(0x64800001u) == 0);   // just outside
    CHECK(lobbycode::AddressClass(0x7F000001u) == 3 && lobbycode::AddressClass(0xA9FE0001u) == 3);   // 127/8, 169.254/16
    CHECK(lobbycode::AddressClass(0x00000000u) == 3);
}

TEST(lobbycode_host_verdicts) {
    // The host situations of docs/design/lobby-code.md ("Where it can fail") and the address each code carries.
    const uint32_t lan = 0xC0A80114u, pub = 0xCB007107u;   // 192.168.1.20, 203.0.113.7
    lobbycode::HostFacts base; base.haveLan = true; base.lanIp = lan; base.localPort = 47801;
    using V = lobbycode::Verdict;
    {   // STUN off or unanswered: no internet code
        lobbycode::HostFacts f = base; f.mapped = true; f.extPort = 47801; f.haveExt = true; f.extIp = pub;
        const auto h = lobbycode::PickHostCode(f);
        CHECK(h.verdict == V::kNoStun && h.ip == 0);
    }
    {   // the PC itself has the public address
        lobbycode::HostFacts f = base; f.lanIp = pub; f.stun = true; f.stunIp = pub; f.stunPort = 47801;
        const auto h = lobbycode::PickHostCode(f);
        CHECK(h.verdict == V::kPublic && h.ip == pub && h.port == 47801);
    }
    {   // one router, UPnP mapped 47802 -> 47801 (718 conflict skipped), router external == STUN: the mapped port
        lobbycode::HostFacts f = base; f.mapped = true; f.extPort = 47802; f.haveExt = true; f.extIp = pub;
        f.stun = true; f.stunIp = pub; f.stunPort = 51000;
        const auto h = lobbycode::PickHostCode(f);
        CHECK(h.verdict == V::kOk && h.ip == pub && h.port == 47802);
    }
    {   // ISP carrier-grade NAT: the router's external address in 100.64/10
        lobbycode::HostFacts f = base; f.mapped = true; f.extPort = 47801; f.haveExt = true; f.extIp = 0x64400007u;
        f.stun = true; f.stunIp = pub; f.stunPort = 51000;
        const auto h = lobbycode::PickHostCode(f);
        CHECK(h.verdict == V::kCgnat && h.ip == pub && h.port == 51000);
    }
    {   // a router behind another router: the external address is private
        lobbycode::HostFacts f = base; f.mapped = true; f.extPort = 47801; f.haveExt = true; f.extIp = 0x0A000002u;
        f.stun = true; f.stunIp = pub; f.stunPort = 51000;
        const auto h = lobbycode::PickHostCode(f);
        CHECK(h.verdict == V::kDoubleNat && h.ip == pub && h.port == 51000);
    }
    {   // no UPnP gateway (or Upnp=0): the STUN mapping, with the forward-a-port advice
        lobbycode::HostFacts f = base; f.stun = true; f.stunIp = pub; f.stunPort = 51000;
        const auto h = lobbycode::PickHostCode(f);
        CHECK(h.verdict == V::kNoUpnp && h.ip == pub && h.port == 51000);
    }
    {   // negative control: mapped, external public but not the STUN address (a second line / VPN) is not OK
        lobbycode::HostFacts f = base; f.mapped = true; f.extPort = 47801; f.haveExt = true; f.extIp = 0xC6336401u;
        f.stun = true; f.stunIp = pub; f.stunPort = 51000;
        CHECK(lobbycode::PickHostCode(f).verdict == V::kNoUpnp);
    }
    CHECK(strcmp(lobbycode::VerdictName(V::kDoubleNat), "DOUBLE_NAT") == 0 && strcmp(lobbycode::VerdictName(V::kOk), "OK") == 0);
    for (int v = 0; v <= (int)V::kNoUpnp; ++v) CHECK(lobbycode::VerdictAdvice((V)v)[0] != 0);
}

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

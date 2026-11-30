#pragma once
// Lobby codes (docs/design/lobby-code.md): an IPv4 address + UDP port as 12 Crockford-base32 symbols, shown
// XXXX-XXXX-XXXX. A port of v1 src/lobby_code.{h,cpp} (feat/lobby-ui, the same format and vectors).
//   bytes : a, b, c, d (dotted order), then the port big-endian
//   check : CRC-16/CCITT-FALSE of those 6 bytes, low 12 bits
//   value : (48-bit bytes << 12) | check = 60 bits = 12 symbols of 5 bits, most significant first
// Python twin: tools/lobby_code.py. Vectors: tools/testdata/lobby_codes.txt -> the generated lobbycode_vectors.h
// (py -3.14 tools\lobby_code.py --gen-header; its --selftest fails when the header drifts).
// Pure functions: no socket, no config, no log (net.cpp logs the self test). Unit tests: v2/tests/test_lobbycode.cpp.
#include <cstddef>
#include <cstdint>

namespace v2::net::lobbycode {

constexpr size_t kTextBytes = 15;   // "XXXX-XXXX-XXXX" + NUL

// ipv4: host order, a.b.c.d == a << 24 | b << 16 | c << 8 | d. Always succeeds for a non-null out.
bool Encode(uint32_t ipv4, uint16_t port, char out[kTextBytes]);

// Either case; '-' and spaces ignored; O -> 0, I/L -> 1. Exactly 12 symbols and a matching 12-bit check, else false
// with the outputs untouched.
bool Decode(const char* text, uint32_t* ipv4, uint16_t* port);

// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection, no final xor). Check value: "123456789" -> 0x29B1.
uint16_t Crc16CcittFalse(const uint8_t* data, size_t n);

// Every vector of the generated table, the CRC check value, and the negative controls (every single-symbol
// substitution and adjacent swap of every valid code must be rejected). One line into msg (no newline):
// "[Lobby] code selftest: PASS n=<vectors> subs=<k> swaps=<j>" or "[Lobby] code selftest: FAIL <which>".
bool SelfTest(char* msg, size_t msgSize);

}  // namespace v2::net::lobbycode

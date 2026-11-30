#pragma once
// Minimal STUN (RFC 5389) Binding client codec for lobby host mode (docs/design/lobby-code.md, host step 3): the request
// goes out of the game socket and the answer names the address the internet sees for it. A port of v1 src/stun.{h,cpp}
// (feat/lobby-ui). Pure byte code: no socket, no DNS (net/lobby.cpp resolves the server, net.cpp sends and receives).
// Unit tests: v2/tests/test_stun.cpp.
#include <cstddef>
#include <cstdint>

namespace v2::net::stun {

constexpr uint32_t kMagicCookie = 0x2112A442;   // RFC 5389 s6
constexpr size_t   kRequestBytes = 20;

// 20-byte Binding Request (no attributes) with the given 12-byte transaction id.
void BuildRequest(uint8_t out[kRequestBytes], const uint8_t tid[12]);

// True when buf has the shape of a STUN message (top two bits 00, the cookie at bytes 4..8, a length that is a multiple
// of 4 and fits). A v2 datagram never passes: its byte 0 is 'A' (0x41, top bits 01; net/codec.h magic "AC42"). This is
// how the net thread routes a STUN answer off the shared game socket.
bool LooksLikeStun(const uint8_t* buf, size_t n);

// A Binding Success Response for transaction `tid` -> its XOR-MAPPED-ADDRESS (or, from an RFC 3489 server, its
// MAPPED-ADDRESS) IPv4 in host order. False for anything else (another transaction, an error response, IPv6 only).
bool ParseResponse(const uint8_t* buf, size_t n, const uint8_t tid[12], uint32_t* ip, uint16_t* port);

// RFC 5769 s2.2 sample IPv4 response (192.0.2.1:32853) plus negatives (wrong transaction, truncated, a v2 datagram, our
// own request shape). One line into msg (no newline): "[Lobby] stun selftest: PASS|FAIL (...)".
bool SelfTest(char* msg, size_t msgSize);

}  // namespace v2::net::stun

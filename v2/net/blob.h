#pragma once
// net/blob: one big byte string per channel, from the host to every joined peer, carried by the reliable event channel and
// run entirely on the net thread, so it works at the title menu (no game tick drains events there). Any thread offers or
// reads under a lock; the net thread streams (Pump) and assembles (OnEvent). Pure: no engine, no logging (net.cpp logs).
// First user: sync/savefollow ([Coop] SaveFollow), the host's save bytes for the guest.
//
// Wire (event types 45-47, reserved in sync/kinds.h), per peer in order on the reliable channel:
//   begin  netId = version | chan u8 | size u32 | crc32 u32 | tag u32 (the offerer's own label, e.g. the save key)
//   chunk  netId = offset  | chan u8 | version u32 | data (<= kChunkData bytes)
//   end    netId = version | chan u8
// A newer offer restarts the stream from its begin; the receiver drops chunks of any other version. Only peer 0 (the host)
// is accepted as a source.
#include "codec.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace v2::net::blob {

constexpr uint16_t kBegin = 45, kChunk = 46, kEnd = 47;
constexpr int      kChannels = 2;
constexpr uint8_t  kChanSave = 0;
constexpr uint32_t kMaxBytes = 4u << 20;
constexpr uint32_t kChunkData = (uint32_t)kMaxEventPayload - 5;

uint32_t Crc32(const uint8_t* p, size_t n);

// ---- any thread ------------------------------------------------------------------------------------------------------
// The newest content of `chan`; every live peer gets it (and a peer that joins later). Returns its version (0 = refused:
// a bad channel, empty, or over kMaxBytes). The same bytes as the current offer keep the current version.
uint32_t Offer(uint8_t chan, const uint8_t* p, uint32_t n, uint32_t tag);
struct Got { uint32_t version = 0, size = 0, crc = 0, tag = 0; uint8_t from = kNoPeer; };
bool Latest(uint8_t chan, Got& g);                                  // the newest complete blob received
bool CopyLatest(uint8_t chan, std::vector<uint8_t>& out, Got& g);   // the same, with its bytes
bool Receiving(uint8_t chan);                                       // a begin arrived and its end did not yet

// ---- net thread ------------------------------------------------------------------------------------------------------
using PostFn = bool (*)(uint8_t peer, const Event& e);             // false = that peer's window is full: retry later
void Pump(PostFn post, uint32_t liveMask, uint8_t self);
enum class In { kNotBlob, kTaken, kComplete, kBad };
In   OnEvent(uint8_t peer, const Event& e, uint8_t* chanOut);      // kNotBlob: not ours, hand it on
void OnPeer(uint8_t peer, bool joined);                            // (re)joined or left: that peer restarts from a begin

struct Stats { uint32_t offers, sentBegins, sentChunks, sentEnds, recvBegins, recvChunks, recvComplete, recvBad; };
Stats GetStats();
void  ResetForTest();

}  // namespace v2::net::blob

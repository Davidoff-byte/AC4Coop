#pragma once
// Protocol v2 wire format (docs/v2/ARCHITECTURE.md s5). Pure code: no sockets, no engine, no logging; unit-tested in
// v2/tests. Every datagram is a 16-byte header followed by one body of the header's type. All integers little-endian.
#include "wire.h"

namespace v2::net {

constexpr uint32_t kMagic       = 0x32344341u;   // the bytes 'A' 'C' '4' '2'
constexpr uint16_t kProto       = 1;
constexpr size_t   kHeaderBytes = 16;
constexpr size_t   kMaxDatagram = 1170;          // EOS P2P cap (EOS_P2P_MAX_PACKET_SIZE, Transport=eos); was 1200, under every common path MTU
constexpr uint8_t  kNoPeer      = 0xFF;          // sender id before WELCOME assigned one
constexpr size_t   kMaxRecordPayload = 240;      // per STATE record (len is a u8; 241-255 are invalid)
constexpr size_t   kMaxEventPayload  = 64;       // per event (the reliable window keeps 256 per peer)
constexpr int      kMaxPeers    = 8;             // N-ready: peer ids 0 (host) .. 7
constexpr uint8_t  kAllPeers    = 0xFE;          // PostEvent target: every joined peer
constexpr int      kMaxPlayers  = 4;             // [Coop] Players cap: the ship modules keep ghosts in slots 0..3
                                                 // (engine/pvp, engine/shipfire, engine/faction; docs/v2/design/n-players.md)

// StateFwd and Roster exist only when the host has more than two slots (docs/v2/design/n-players.md s2): the guests
// are linked to the host alone (a star), so the host relays what one guest sends to the others.
enum class Type : uint8_t { Hello = 1, Welcome = 2, Bye = 3, Clock = 4, State = 5, Events = 6, StateFwd = 7, Roster = 8 };

// magic u32 | proto u16 | sender u8 | type u8 | seq u32 | evAck u32
struct Header {
    uint16_t proto  = kProto;
    uint8_t  sender = kNoPeer;
    Type     type   = Type::Hello;
    uint32_t seq    = 0;   // this sender's datagram counter toward this receiver, from 1 (stale-drop, loss count)
    uint32_t evAck  = 0;   // cumulative: the receiver's events up to this seq were all delivered here
};
void WriteHeader(Writer& w, const Header& h);
bool ReadHeader(Reader& r, Header& h);   // false: short, not our magic, or another proto (h.proto says which)

// HELLO (joiner -> host), WELCOME (host -> joiner), BYE (either way).
struct Hello   { uint32_t nonce = 0; uint32_t build = 0; char name[16] = {}; };
struct Welcome { uint32_t nonce = 0; uint8_t peerId = 0; uint8_t players = 0; uint32_t session = 0; };
struct Bye     { uint8_t reason = 0; };
enum ByeReason : uint8_t { kByeQuit = 1, kByeFull = 2, kByeProto = 3, kByeTimeout = 4 };

// CLOCK: NTP-style ping/pong in each side's local microseconds. t0 = ping sent (pinger), t1 = ping received and
// t2 = pong sent (ponger); the pinger adds t3 = pong received.
struct Clock { uint8_t pong = 0; uint32_t id = 0; uint64_t t0 = 0, t1 = 0, t2 = 0; };

void WriteHello(Writer& w, const Hello& b);
bool ReadHello(Reader& r, Hello& b);
void WriteWelcome(Writer& w, const Welcome& b);
bool ReadWelcome(Reader& r, Welcome& b);
void WriteBye(Writer& w, const Bye& b);
bool ReadBye(Reader& r, Bye& b);
void WriteClock(Writer& w, const Clock& b);
bool ReadClock(Reader& r, Clock& b);

// STATE (unreliable, newest wins per object): stamp u64 (host-time us) | count u8 | records.
// A record is self-delimiting, so a receiver skips kinds it does not know: netId u32 | kind u8 | mask u16 | len u8 | data
// (<= 240 B: the avatar animation record is up to ~214 B, docs/v2/design/phase2-foot.md).
struct Record { uint32_t netId = 0; uint8_t kind = 0; uint16_t mask = 0; uint8_t len = 0; uint8_t data[kMaxRecordPayload] = {}; };
constexpr size_t kStateHead      = 9;
constexpr size_t kRecordOverhead = 8;

// EVENTS (reliable, ordered): firstSeq u32 | count u8 | events, the contiguous run firstSeq .. firstSeq+count-1.
// An event: type u16 | netId u32 | len u8 | data. count 0 = a pure ack (the header's evAck).
// A routed event (N players only, through the host) sets len's top bit and carries origin u8 | dest u8 before its data:
//  - a guest's event for another guest (dest = that peer) or for every peer (dest = kAllPeers) goes to the host routed;
//  - the host delivers the kAllPeers ones itself and forwards both kinds, routed, with the guest's id as origin.
// Plain events (origin = dest = kNoPeer) are written exactly as before: two-player wire bytes do not change.
struct Event {
    uint16_t type = 0; uint32_t netId = 0; uint8_t len = 0; uint8_t data[kMaxEventPayload] = {};
    uint8_t  origin = kNoPeer, dest = kNoPeer;   // routing; both kNoPeer = a plain event
    bool Routed() const { return origin != kNoPeer || dest != kNoPeer; }
};
constexpr size_t  kEventsHead    = 5;
constexpr size_t  kEventOverhead = 7;
constexpr size_t  kRouteBytes    = 2;
constexpr uint8_t kRoutedLen     = 0x80;   // len's top bit (kMaxEventPayload < 0x80)
inline size_t EventBytes(const Event& e) { return kEventOverhead + (e.Routed() ? kRouteBytes : 0) + e.len; }

// STATEFWD (host -> guest, N players only): one guest's STATE records relayed. origin u8 | fseq u32 | stamp u64 | count u8
// | records. fseq is the host's forward counter (one per host process, never reused), so a guest drops a forward older
// than the newest it saw from that origin; a body too big for one datagram is split and its pieces share one fseq.
constexpr size_t kStateFwdHead = 5 + kStateHead;
size_t BeginStateFwd(Writer& w, uint8_t origin, uint32_t fseq, uint64_t stampUs);   // returns the count's offset
bool   ReadStateFwdHead(Reader& r, uint8_t& origin, uint32_t& fseq, uint64_t& stampUs, uint8_t& count);

// ROSTER (host -> guest, N players only, every 250 ms and on every change): the guests the host holds. count u8 |
// {id u8 | flags u8 (1 = live at the host) | gen u8 (the host's join counter of that slot)} x count.
struct RosterEntry { uint8_t id = 0, flags = 0, gen = 0; };
constexpr uint8_t kRosterLive = 1;
void WriteRoster(Writer& w, const RosterEntry* e, uint8_t n);
bool ReadRoster(Reader& r, RosterEntry* e, uint8_t cap, uint8_t& n);   // false: short or more than cap entries

// Builders: Begin* writes the body head and returns the offset of its count; Add* appends one item only if it fits
// (false = full, nothing written); EndCount patches the count.
size_t BeginState(Writer& w, uint64_t stampUs);
size_t BeginEvents(Writer& w, uint32_t firstSeq);
bool   AddRecord(Writer& w, const Record& rec);
bool   AddEvent(Writer& w, const Event& ev);
inline void EndCount(Writer& w, size_t countOff, uint8_t count) { w.Patch8(countOff, count); }

bool ReadStateHead(Reader& r, uint64_t& stampUs, uint8_t& count);
bool ReadEventsHead(Reader& r, uint32_t& firstSeq, uint8_t& count);
bool ReadRecord(Reader& r, Record& rec);   // false: short or len > kMaxRecordPayload
bool ReadEvent(Reader& r, Event& ev);      // false: short or len > kMaxEventPayload

}  // namespace v2::net

#pragma once
// The net module (docs/v2/ARCHITECTURE.md s3, s5): one UDP socket and one net thread that owns the Session. The game
// tick talks to it only through SPSC rings and atomics: it posts events and STATE bodies, and drains decoded records and
// events. The net thread never calls the engine (R4).
//
// Roles ([Net] Mode): host = listen on LocalPort; join = an ephemeral port, HELLO to PeerIP:PeerPort; manual = the
// same-PC rig: the first copy on this PC (instance slot 1) hosts, later copies join PeerIP:PeerPort. The network role
// is the authority role (the host owns the world).
#include "codec.h"
#include "registry.h"

#include <cstdint>

namespace v2::net {

bool Start();     // init thread; false = no socket (logged); the game runs on without co-op. Mode=host also starts the
                  // lobby host thread (net/lobby.h: UPnP, STUN, the codes)
void Stop();

bool     IsHost();
uint8_t  SelfId();               // 0 host; the assigned id after WELCOME; kNoPeer before
bool     PeerLive(uint8_t peer);
int      LivePeers();
bool     HostClockSynced();
uint64_t HostNowUs();            // host time; on a joiner local + PeerClock offset, never runs backwards

// ---- game tick only ------------------------------------------------------------------------------------------------
bool PostEvent(uint8_t peer, const Event& e);                // peer kAllPeers (0xFE) = every peer; false = ring full
bool SendState(const uint8_t* body, size_t n);              // one STATE body (BeginState .. EndCount); false = full

struct InRecord { uint8_t peer; uint64_t stampUs; Record rec; };
struct InEvent  { uint8_t peer; Event ev; };
using RecordFn = void (*)(const InRecord&);
using EventFn  = void (*)(const InEvent&);
void OnRecordKind(uint8_t kind, RecordFn fn);                // init only: who handles each record kind / event type
void OnEventType(uint16_t type, EventFn fn);
void TickDrain();                                            // the net tick module: dispatch everything received

// ---- lobby host thread only (net/lobby.cpp): one STUN Binding request through the game socket ----------------------
// The net thread sends it from the game socket (so the mapping the server reports is the one a guest must reach) and
// routes the answer off the shared socket by its STUN header. One request at a time; a new post replaces the old one.
bool StunPost(uint32_t serverIp, uint16_t serverPort, const uint8_t tid[12]);   // false = no socket / net thread
bool StunAnswer(uint32_t* ip, uint16_t* port);                                  // true once (then the slot is free)
void StunCancel();

}  // namespace v2::net

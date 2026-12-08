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

#include <cstddef>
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
// Host time at a local clock reading taken earlier this frame (a tick's start): HostNowUs() minus the time since.
// S-sea-ai run 10 (2026-11-30): sampling HostNowUs() at the call, a few ms into the frame by a varying amount, put 21.9 %
// of 60 fps frames over 15 m/s^2 (1 ms of skew on an 8 m/s ship is 8 mm; the bar at 60 fps is 4 mm).
uint64_t HostAtLocal(uint64_t localUs);

// ---- game tick only ------------------------------------------------------------------------------------------------
bool PostEvent(uint8_t peer, const Event& e);                // peer kAllPeers (0xFE) = every peer; false = ring full
bool SendState(const uint8_t* body, size_t n);              // one STATE body (BeginState .. EndCount); false = full

struct InRecord { uint8_t peer; uint64_t stampUs; Record rec; };
struct InEvent  { uint8_t peer; Event ev; };
using RecordFn = void (*)(const InRecord&);
using EventFn  = void (*)(const InEvent&);
void OnRecordKind(uint8_t kind, RecordFn fn);
// Init only: fn runs on the net thread every loop (<= 5 ms apart) while the game tick may be stopped (a paused world).
// Pure reads and SendState only (sync/pausebeat).
void SetNetThreadHook(void (*fn)(uint64_t nowUs));                // init only: who handles each record kind / event type
void OnEventType(uint16_t type, EventFn fn);
void TickDrain();                                            // the net tick module: dispatch everything received

// ---- lobby host thread only (net/lobby.cpp): one STUN Binding request through the game socket ----------------------
// The net thread sends it from the game socket (so the mapping the server reports is the one a guest must reach) and
// routes the answer off the shared socket by its STUN header. One request at a time; a new post replaces the old one.
bool StunPost(uint32_t serverIp, uint16_t serverPort, const uint8_t tid[12]);   // false = no socket / net thread
bool StunAnswer(uint32_t* ip, uint16_t* port);                                  // true once (then the slot is free)
void StunCancel();

// ---- lobby UI thread only (net/lobby_ui.cpp) -------------------------------------------------------------------------
// Mode=join, not yet joined: decode `text` (a pasted code) and point the joiner at that host (the net thread applies
// it). False + err when the code is invalid, the mode is not join, or a host is already joined.
bool JoinByCode(const char* text, char* err, size_t errN);
void JoinTargetText(char* out, size_t n);                    // the code (or PeerIP:port) HELLO goes to; "" = idle

}  // namespace v2::net

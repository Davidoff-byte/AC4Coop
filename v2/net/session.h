#pragma once
// The protocol v2 session (docs/v2/ARCHITECTURE.md s5/s6): handshake and peer ids, time-based link state, the per-peer
// reliable event channel, the PeerClock pings, stale-state drop and loss counts. Pure code with explicit time: it never
// touches a socket or the engine. The net thread owns one Session and feeds it datagrams and its 1-10 ms poll; the unit
// tests run two of them over simulated links (v2/tests/test_session.cpp).
#include "codec.h"
#include "peerclock.h"
#include "reliable.h"

namespace v2::net {

struct Addr {
    uint32_t ip = 0;     // host byte order: a.b.c.d = a << 24 | b << 16 | c << 8 | d
    uint16_t port = 0;
};
inline bool operator==(const Addr& a, const Addr& b) { return a.ip == b.ip && a.port == b.port; }

constexpr uint64_t kLinkDownUs    = 500000;      // a peer is live while any datagram arrived in the last 500 ms (W-P3-1)
constexpr uint64_t kPingEveryUs   = 100000;      // CLOCK ping 10 Hz = the keepalive
constexpr uint64_t kHelloEveryUs  = 250000;
constexpr uint64_t kRehelloUs     = 2000000;     // a joiner whose host was down this long says HELLO again
constexpr uint64_t kDropPeerUs    = 10000000;    // the host frees a peer silent for 10 s
constexpr uint64_t kAckDelayUs    = 5000;        // an owed ack rides on the next datagram, or goes alone after 5 ms
constexpr uint64_t kMinRtoUs      = 50000;
constexpr uint64_t kRosterEveryUs = 250000;      // N players: the host's roster to every guest (and on every change)
constexpr uint64_t kHoldUnknownUs = 2000000;     // guest: how long a routed event waits unacked for the roster to name its origin

struct SessionConfig {
    bool     host = false;
    Addr     hostAddr;            // joiner: where HELLO goes; ip or port 0 = idle (no HELLO; lobby: no valid code yet)
    uint8_t  players = 2;         // host: peer slots including itself (2 .. kMaxPeers)
    uint32_t build = 0;           // first 4 bytes of the ASI sha256 (logged by the owner, not enforced)
    uint32_t nonce = 0;           // random per process start
    char     name[16] = {};
};

// What a session reports, in order. Implemented by the net thread (sendto, SPSC pushes) and by the tests.
class SessionSink {
public:
    virtual ~SessionSink() = default;
    virtual void Send(const Addr& to, const uint8_t* p, size_t n) = 0;
    virtual void OnRecord(uint8_t peer, uint64_t stampUs, const Record& r) = 0;   // STATE; stamp in host time
    virtual void OnEvent(uint8_t peer, const Event& e) = 0;                          // in order per sender, once
    virtual void OnLink(uint8_t peer, bool up, uint32_t gapMs) = 0;                  // edges only
    virtual void OnPeer(uint8_t peer, bool joined, uint32_t session) = 0;            // membership
    // Room for one more OnEvent: false leaves the event unacked (the sender sends it again) instead of acking an event
    // the receiver would have to drop (review 2026-12-05: the 1024-deep ring overflowed during a world load).
    virtual bool CanTakeEvent() { return true; }
};

// N players (host slots > 2, docs/v2/design/n-players.md s2): what the relay did. Host: forwards and held events;
// guest: what arrived through the host.
struct RelayStats {
    uint64_t fwdStateDatagrams = 0, fwdRecords = 0, fwdEvents = 0, heldEvents = 0, deliveredRouted = 0, badRoute = 0;
    uint64_t rosterTx = 0, rosterRx = 0, staleFwd = 0, unknownFwd = 0;
};

struct PeerStats {
    bool     joined, live;
    uint64_t rxDatagrams, txDatagrams, lost, late, stale, linkDowns;
    uint32_t pendingEvents;
    uint64_t resentEvents;
    uint32_t rttUs;
    int64_t  offsetUs;            // that peer's clock - ours (valid when clockSynced)
    bool     clockSynced;
    int64_t  levelAllUs, levelLowUs;   // PeerClock's raw levels, both modes (the [Stats] clock line)
    double   slopePpm;
};

class Session {
public:
    void Start(const SessionConfig& c, SessionSink* sink, uint64_t nowUs);
    void OnDatagram(uint64_t nowUs, const Addr& from, const uint8_t* p, size_t n);
    void Poll(uint64_t nowUs);
    bool PostEvent(uint8_t peer, const Event& e);              // kAllPeers = every joined peer; false = a target's window
                                                                // is full (nothing queued: retry later); no target = true
    void SendState(uint64_t nowUs, const uint8_t* body, size_t n);   // one STATE body to every joined peer
    void Stop(uint64_t nowUs);                                  // BYE to every peer
    bool Retarget(const Addr& host);                            // joiner not yet joined: HELLO goes here from the next
                                                                // poll (lobby F8); false on a host or once joined

    bool     IsHost() const { return cfg_.host; }
    uint8_t  SelfId() const { return self_; }                   // 0 host; assigned after WELCOME; kNoPeer before
    bool     Joined() const { return cfg_.host || self_ != kNoPeer; }
    bool     Relay() const { return cfg_.host ? cfg_.players > 2 : hostPlayers_ > 2; }   // N players: the host relays
    const RelayStats& Relayed() const { return relay_; }
    bool     RemoteKnown(uint8_t id) const { return id < kMaxPeers && remote_[id].known; }   // guest: a guest via the host
    bool     HostClockSynced() const;
    int64_t  HostOffsetUs() const;                              // host time = local + this (0 on the host)
    bool     Stats(uint8_t peer, PeerStats& out) const;
    uint32_t SessionId() const { return session_; }
    // why the last peer left (read in SessionSink::OnPeer(joined=false); two-machine run 2: the guest left 3x with no reason logged)
    const char* LastLeave() const { return lastLeave_; }
    uint32_t Refused() const { return refused_; }               // joiner: BYE(full) answers to our HELLO

private:
    struct Peer {
        bool       used = false;
        uint8_t    id = 0;
        Addr       addr;
        uint32_t   nonce = 0;
        uint32_t   txSeq = 0, rxSeqMax = 0, rxStateSeq = 0;
        uint64_t   lastRxUs = 0, lastTxUs = 0, downSinceUs = 0, lastPingUs = 0, ackOwedUs = 0;
        bool       live = false, ackOwed = false;
        // Host: the joiner answered after our WELCOME (any datagram but HELLO from its address), so the address is real.
        // Until then it gets only WELCOME (no pings, state, roster or events), modules are not told it joined, and it is
        // freed after kRehelloUs (review 2026-12-05: a spoofed HELLO made the host stream to a victim for 10 s).
        bool       verified = false;
        uint64_t   holdSinceUs = 0;   // guest: a routed event from a guest the roster has not named yet waits from here
        uint32_t   pingId = 0;
        uint64_t   rx = 0, tx = 0, lost = 0, late = 0, stale = 0, downs = 0;
        ReliableTx out;
        ReliableRx in;
        PeerClock  clock;
    };
    Peer*  ByAddr(const Addr& a);
    Peer*  ById(uint8_t id);
    void   Reset(Peer& p, uint8_t id, const Addr& a, uint32_t nonce, uint64_t nowUs);
    void   SendTo(Peer& p, Type t, const uint8_t* body, size_t n, uint64_t nowUs);
    void   SendRaw(const Addr& to, Type t, uint32_t evAck, uint32_t seq, const uint8_t* body, size_t n);
    void   OnHello(uint64_t nowUs, const Addr& from, Reader& r);
    void   OnWelcome(uint64_t nowUs, const Addr& from, Reader& r);
    void   Leave(Peer& p, const char* why);
    void   PollPeer(Peer& p, uint64_t nowUs);
    uint64_t Rto(const Peer& p) const;
    // N players (Relay()): the host's side
    void   ForwardState(uint8_t origin, const uint8_t* body, size_t n, uint64_t nowUs);
    bool   RouteRoom(uint8_t from, const Event& e) const;     // every target of a guest's routed event has window room
    void   Route(uint8_t from, const Event& e);              // deliver / forward a guest's routed event
    void   SendRoster(uint64_t nowUs);
    // N players: the guest's side
    void   ApplyRoster(const RosterEntry* e, uint8_t n);
    void   DropRemote(uint8_t id);
    void   RemotesDown();

    SessionConfig cfg_;
    SessionSink*  sink_ = nullptr;
    Peer          peers_[kMaxPeers];
    uint8_t       self_ = kNoPeer;
    const char*   lastLeave_ = "";
    uint32_t      session_ = 0;
    uint64_t      lastHelloUs = 0, helloHoldUntilUs_ = 0;
    uint32_t      refused_ = 0;
    // N players
    struct Remote { bool known = false, live = false; uint8_t gen = 0; uint32_t fseq = 0; };
    uint8_t       hostPlayers_ = 0;           // guest: the host's slot count from WELCOME
    Remote        remote_[kMaxPeers];         // guest: the other guests, as the host's roster names them
    uint8_t       gen_[kMaxPeers] = {};       // host: joins per slot (a rejoin under the same id is a new peer)
    uint32_t      fwdSeq_ = 0;                // host: the STATEFWD counter
    uint64_t      lastRosterUs_ = 0;
    bool          rosterDirty_ = false;
    RelayStats    relay_;
};

}  // namespace v2::net

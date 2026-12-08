#include "session.h"

#include <cstring>

namespace v2::net {

void Session::Start(const SessionConfig& c, SessionSink* sink, uint64_t nowUs) {
    cfg_ = c;
    if (cfg_.players < 2) cfg_.players = 2;
    if (cfg_.players > kMaxPeers) cfg_.players = kMaxPeers;
    sink_ = sink;
    for (Peer& p : peers_) p.used = false;
    self_ = cfg_.host ? 0 : kNoPeer;
    session_ = cfg_.host ? ((cfg_.nonce * 2654435761u) | 1u) : 0;   // the host's session id: non-zero, per process start
    lastHelloUs = 0;
    hostPlayers_ = 0; fwdSeq_ = 0; lastRosterUs_ = 0; rosterDirty_ = false; relay_ = RelayStats{};
    for (Remote& m : remote_) m = Remote{};
    (void)nowUs;
}

Session::Peer* Session::ByAddr(const Addr& a) {
    for (Peer& p : peers_) if (p.used && p.addr == a) return &p;
    return nullptr;
}

Session::Peer* Session::ById(uint8_t id) { return id < kMaxPeers && peers_[id].used ? &peers_[id] : nullptr; }

void Session::Reset(Peer& p, uint8_t id, const Addr& a, uint32_t nonce, uint64_t nowUs) {
    p.used = true; p.id = id; p.addr = a; p.nonce = nonce;
    p.txSeq = p.rxSeqMax = p.rxStateSeq = 0;
    p.lastRxUs = nowUs; p.lastTxUs = p.downSinceUs = p.lastPingUs = p.ackOwedUs = 0;
    p.live = true; p.ackOwed = false;
    p.verified = !cfg_.host;   // a joiner's host answered our HELLO with WELCOME; a host waits for the joiner's next datagram
    p.holdSinceUs = 0;
    p.pingId = 0;
    p.rx = p.tx = p.lost = p.late = p.stale = p.downs = 0;
    p.out = ReliableTx{};
    p.in = ReliableRx{};
    p.clock = PeerClock{};
}

void Session::SendRaw(const Addr& to, Type t, uint32_t evAck, uint32_t seq, const uint8_t* body, size_t n) {
    uint8_t buf[kMaxDatagram];
    Writer w(buf, sizeof(buf));
    Header h; h.sender = self_; h.type = t; h.seq = seq; h.evAck = evAck;
    WriteHeader(w, h);
    w.Bytes(body, n);
    if (w.ok()) sink_->Send(to, buf, w.size());
}

void Session::SendTo(Peer& p, Type t, const uint8_t* body, size_t n, uint64_t nowUs) {
    SendRaw(p.addr, t, p.in.CumAck(), ++p.txSeq, body, n);
    p.lastTxUs = nowUs; p.ackOwed = false; ++p.tx;   // every datagram carries the ack
}

void Session::Leave(Peer& p, const char* why) {
    if (!p.used) return;
    lastLeave_ = why;
    p.used = false;
    if (p.verified) sink_->OnPeer(p.id, false, session_);   // an unverified joiner was never announced
    if (cfg_.host) rosterDirty_ = true;
    if (!cfg_.host && p.id == 0) {   // the joiner says HELLO again; the guests it reached through the host are gone too
        for (uint8_t id = 1; id < kMaxPeers; ++id) DropRemote(id);
        self_ = kNoPeer; session_ = 0; lastHelloUs = 0; hostPlayers_ = 0;
    }
}

void Session::OnHello(uint64_t nowUs, const Addr& from, Reader& r) {
    Hello hl;
    if (!ReadHello(r, hl)) return;
    Peer* p = ByAddr(from);
    // The joiner restarted (another nonce), or it left us and joins again (a verified peer only says HELLO after its own
    // Leave, e.g. a 2-10 s outage: review 2026-12-05, a WELCOME without a reset left the two reliable channels out of
    // step for good): its old session is gone, it gets a fresh slot.
    if (p && (p->nonce != hl.nonce || p->verified)) { Leave(*p, p->nonce != hl.nonce ? "HELLO with a new nonce (its game restarted)" : "HELLO again (it lost us for 2 s and rejoins)"); p = nullptr; }
    if (!p) {
        int id = -1;
        for (int i = 1; i < cfg_.players; ++i) if (!peers_[i].used) { id = i; break; }
        if (id < 0) {
            uint8_t b[4]; Writer w(b, sizeof(b)); WriteBye(w, Bye{ kByeFull });
            SendRaw(from, Type::Bye, 0, 0, b, w.size());
            return;
        }
        p = &peers_[id];
        Reset(*p, (uint8_t)id, from, hl.nonce, nowUs);
        ++gen_[id];   // announced (OnPeer, roster) once verified
    }
    Welcome wl; wl.nonce = hl.nonce; wl.peerId = p->id; wl.players = cfg_.players; wl.session = session_;
    uint8_t b[16]; Writer w(b, sizeof(b)); WriteWelcome(w, wl);
    SendTo(*p, Type::Welcome, b, w.size(), nowUs);   // also the answer to a repeated HELLO (its WELCOME was lost)
}

void Session::OnWelcome(uint64_t nowUs, const Addr& from, Reader& r) {
    Welcome wl;
    if (!(from == cfg_.hostAddr)) return;   // only from the host we said HELLO to (review 2026-12-05: any source was taken)
    if (!ReadWelcome(r, wl) || wl.nonce != cfg_.nonce || wl.peerId == 0 || wl.peerId >= kMaxPeers || !wl.session) return;
    if (self_ != kNoPeer) {
        if (wl.session == session_ && wl.peerId == self_) return;   // a duplicate WELCOME
        Leave(peers_[0], "a new host session");                   // a new host session replaces the old one
    }
    self_ = wl.peerId; session_ = wl.session; hostPlayers_ = wl.players;
    Reset(peers_[0], 0, from, 0, nowUs);
    sink_->OnPeer(0, true, session_);
}

void Session::OnDatagram(uint64_t nowUs, const Addr& from, const uint8_t* data, size_t n) {
    Reader r(data, n);
    Header h;
    if (!ReadHeader(r, h)) return;
    if (h.type == Type::Hello) { if (cfg_.host) OnHello(nowUs, from, r); return; }
    if (h.type == Type::Welcome) { if (!cfg_.host) OnWelcome(nowUs, from, r); return; }
    Peer* pp = ByAddr(from);
    if (!pp) {
        // The host refused us (full): HELLO again only every 2 s.
        if (!cfg_.host && h.type == Type::Bye && from == cfg_.hostAddr) { helloHoldUntilUs_ = nowUs + 2000000; ++refused_; }
        return;
    }
    Peer& p = *pp;
    if (h.sender != p.id) return;   // stale traffic of an earlier session from the same address
    if (!p.verified) {   // host: the joiner answered our WELCOME, so its address is real: announce it now
        p.verified = true; rosterDirty_ = true;
        sink_->OnPeer(p.id, true, session_);
    }
    if (!p.live) { p.live = true; if (cfg_.host) rosterDirty_ = true; sink_->OnLink(p.id, true, (uint32_t)((nowUs - p.lastRxUs) / 1000)); }
    p.lastRxUs = nowUs; ++p.rx;
    if (h.seq > p.rxSeqMax) { if (p.rxSeqMax && h.seq > p.rxSeqMax + 1) p.lost += h.seq - p.rxSeqMax - 1; p.rxSeqMax = h.seq; }
    else { ++p.late; if (p.lost) --p.lost; }   // reordered: it fills a gap counted as lost
    p.out.OnAck(h.evAck);
    switch (h.type) {
    case Type::Bye: {
        Bye b; ReadBye(r, b);
        Leave(p, b.reason == kByeQuit ? "BYE quit (its game closed or its link stopped)" : b.reason == kByeFull ? "BYE full"
               : b.reason == kByeProto ? "BYE protocol" : b.reason == kByeTimeout ? "BYE timeout" : "BYE unknown reason");
        return;
    }
    case Type::Clock: {
        Clock c;
        if (!ReadClock(r, c)) return;
        if (!c.pong) {
            c.pong = 1; c.t1 = nowUs; c.t2 = nowUs;   // answered inline: receive and send time are the same instant
            uint8_t b[32]; Writer w(b, sizeof(b)); WriteClock(w, c);
            SendTo(p, Type::Clock, b, w.size(), nowUs);
        } else {
            p.clock.OnSample(c.t0, c.t1, c.t2, nowUs);
        }
        return;
    }
    case Type::State: {
        if (h.seq <= p.rxStateSeq) { ++p.stale; return; }   // older than a state already delivered: newest wins
        p.rxStateSeq = h.seq;
        uint64_t stamp = 0; uint8_t count = 0;
        if (!ReadStateHead(r, stamp, count)) return;
        if (cfg_.host && Relay()) ForwardState(p.id, data + kHeaderBytes, n - kHeaderBytes, nowUs);   // to the other guests
        for (uint8_t i = 0; i < count; ++i) { Record rec; if (!ReadRecord(r, rec)) break; sink_->OnRecord(p.id, stamp, rec); }
        return;
    }
    case Type::StateFwd: {   // guest: another guest's records, relayed by the host
        if (cfg_.host || p.id != 0) return;
        uint8_t origin = 0, count = 0; uint32_t fseq = 0; uint64_t stamp = 0;
        if (!ReadStateFwdHead(r, origin, fseq, stamp, count) || origin == 0 || origin >= kMaxPeers || origin == self_) { ++relay_.badRoute; return; }
        Remote& m = remote_[origin];
        if (!m.known) { ++relay_.unknownFwd; return; }   // before the roster named it: nobody to hand it to yet
        if (fseq < m.fseq) { ++relay_.staleFwd; return; }   // older than one delivered (pieces of one body share fseq)
        m.fseq = fseq;
        for (uint8_t i = 0; i < count; ++i) { Record rec; if (!ReadRecord(r, rec)) break; sink_->OnRecord(origin, stamp, rec); }
        return;
    }
    case Type::Roster: {
        if (cfg_.host || p.id != 0) return;
        RosterEntry e[kMaxPeers]; uint8_t cnt = 0;
        if (!ReadRoster(r, e, kMaxPeers, cnt)) return;
        ++relay_.rosterRx;
        ApplyRoster(e, cnt);
        return;
    }
    case Type::Events: {
        uint32_t first = 0; uint8_t count = 0;
        if (!ReadEventsHead(r, first, count)) return;
        for (uint8_t i = 0; i < count; ++i) {
            Event e;
            if (!ReadEvent(r, e)) break;
            // A guest's routed event waits unacked (the guest sends it again) while a guest it goes to has a full window:
            // the relay never drops a reliable event.
            if (cfg_.host && e.Routed() && first + i == p.in.Expected() && !RouteRoom(p.id, e)) { ++relay_.heldEvents; break; }
            // Guest: a routed event from a guest the roster has not named yet waits unacked (the host sends it again)
            // instead of being acked and dropped (review 2026-12-05: it raced the unreliable roster), at most
            // kHoldUnknownUs, after which it is taken and dropped as before so the channel cannot stall.
            if (!cfg_.host && e.Routed() && p.id == 0 && first + i == p.in.Expected() && e.origin != 0 && e.origin < kMaxPeers &&
                e.origin != self_ && !remote_[e.origin].known) {
                if (!p.holdSinceUs) p.holdSinceUs = nowUs;
                if (nowUs - p.holdSinceUs < kHoldUnknownUs) { ++relay_.unknownFwd; break; }
            }
            if (first + i == p.in.Expected() && !sink_->CanTakeEvent()) break;   // full inbound ring: the sender retries
            if (!p.in.Accept(first + i)) continue;
            p.holdSinceUs = 0;
            if (!e.Routed()) { sink_->OnEvent(p.id, e); continue; }
            if (cfg_.host) { Route(p.id, e); continue; }
            // guest: the host relays another guest's event; its origin is that guest
            if (p.id != 0 || e.origin == 0 || e.origin >= kMaxPeers || e.origin == self_ || !remote_[e.origin].known) { ++relay_.badRoute; continue; }
            const uint8_t origin = e.origin;
            e.origin = e.dest = kNoPeer;
            ++relay_.deliveredRouted;
            sink_->OnEvent(origin, e);
        }
        if (count && !p.ackOwed) { p.ackOwed = true; p.ackOwedUs = nowUs; }
        return;
    }
    default: return;
    }
}

uint64_t Session::Rto(const Peer& p) const {
    const uint64_t rtt = p.clock.RttUs();
    if (!rtt) return 200000;   // no RTT measured yet
    return 2 * rtt > kMinRtoUs ? 2 * rtt : kMinRtoUs;
}

void Session::PollPeer(Peer& p, uint64_t nowUs) {
    if (!p.verified) {   // host: an unverified joiner gets only the WELCOME each of its HELLOs asks for; freed after 2 s
        if (nowUs - p.lastRxUs >= kRehelloUs) Leave(p, "never verified (no HELLO for 2 s)");
        return;
    }
    const bool live = nowUs - p.lastRxUs < kLinkDownUs;
    if (p.live && !live) {
        p.live = false; ++p.downs; p.downSinceUs = p.lastRxUs;
        sink_->OnLink(p.id, false, (uint32_t)((nowUs - p.lastRxUs) / 1000));
        if (cfg_.host) rosterDirty_ = true;
        else if (p.id == 0) RemotesDown();   // the guests behind the host are unreachable while it is
    }
    if (!p.live && nowUs - p.lastRxUs >= (cfg_.host ? kDropPeerUs : kRehelloUs)) { Leave(p, cfg_.host ? "silent 10 s" : "silent 2 s (HELLO again)"); return; }
    if (nowUs - p.lastPingUs >= kPingEveryUs) {
        p.lastPingUs = nowUs;
        Clock c; c.id = ++p.pingId; c.t0 = nowUs;
        uint8_t b[32]; Writer w(b, sizeof(b)); WriteClock(w, c);
        SendTo(p, Type::Clock, b, w.size(), nowUs);
    }
    for (int k = 0; k < 4; ++k) {   // at most 4 event datagrams per poll
        uint8_t b[kMaxDatagram - kHeaderBytes];
        Writer w(b, sizeof(b));
        if (!p.out.Fill(w, nowUs, Rto(p))) break;
        SendTo(p, Type::Events, b, w.size(), nowUs);
    }
    if (p.ackOwed && nowUs - p.ackOwedUs >= kAckDelayUs) {   // nothing went out since the events arrived: a pure ack
        uint8_t b[8]; Writer w(b, sizeof(b));
        EndCount(w, BeginEvents(w, p.out.NextSeq()), 0);
        SendTo(p, Type::Events, b, w.size(), nowUs);
    }
}

void Session::Poll(uint64_t nowUs) {
    if (!cfg_.host && self_ == kNoPeer) {
        if (!cfg_.hostAddr.ip || !cfg_.hostAddr.port) return;   // idle joiner: nobody to say HELLO to
        if (nowUs < helloHoldUntilUs_) return;
        if (!lastHelloUs || nowUs - lastHelloUs >= kHelloEveryUs) {
            lastHelloUs = nowUs;
            Hello hl; hl.nonce = cfg_.nonce; hl.build = cfg_.build; memcpy(hl.name, cfg_.name, sizeof(hl.name));
            uint8_t b[32]; Writer w(b, sizeof(b)); WriteHello(w, hl);
            SendRaw(cfg_.hostAddr, Type::Hello, 0, 0, b, w.size());
        }
        return;
    }
    for (Peer& p : peers_) if (p.used) PollPeer(p, nowUs);
    if (cfg_.host && Relay() && (rosterDirty_ || nowUs - lastRosterUs_ >= kRosterEveryUs)) SendRoster(nowUs);
}

bool Session::PostEvent(uint8_t peer, const Event& e) {
    if (!cfg_.host && Relay() && self_ != kNoPeer && peer != 0) {
        // N players: a guest reaches the other guests through the host, so an event for one of them, or for everyone,
        // goes to the host routed (codec.h Event). An id the roster does not name: nothing to deliver.
        if (peer != kAllPeers && (peer >= kMaxPeers || !remote_[peer].known)) return true;
        Peer* h = ById(0);
        if (!h) return true;
        if (h->out.Pending() >= ReliableTx::kWindow) return false;
        Event r = e; r.origin = self_; r.dest = peer;
        h->out.Push(r);
        return true;
    }
    // All or nothing among the live targets: a retry after "false" must not hand a second copy to the peers that took
    // the first one. A target that is down with a full window does not hold the others (review 2026-12-05: one crashed
    // guest stalled every host event for 10 s); it misses that event (it is freed at kDropPeerUs anyway).
    for (Peer& p : peers_)
        if (p.used && p.verified && p.live && (peer == kAllPeers || p.id == peer) && p.out.Pending() >= ReliableTx::kWindow) return false;
    for (Peer& p : peers_)
        if (p.used && p.verified && (peer == kAllPeers || p.id == peer)) p.out.Push(e);
    return true;   // no such peer: nothing to deliver
}

void Session::SendState(uint64_t nowUs, const uint8_t* body, size_t n) {
    for (Peer& p : peers_) if (p.used && p.verified) SendTo(p, Type::State, body, n, nowUs);
}

void Session::Stop(uint64_t nowUs) {
    uint8_t b[4]; Writer w(b, sizeof(b)); WriteBye(w, Bye{ kByeQuit });
    for (Peer& p : peers_) if (p.used) { SendTo(p, Type::Bye, b, w.size(), nowUs); Leave(p, "we stopped"); }
}

bool Session::Retarget(const Addr& host) {
    if (cfg_.host || self_ != kNoPeer) return false;
    cfg_.hostAddr = host;
    lastHelloUs = 0; helloHoldUntilUs_ = 0;   // say HELLO at once; a refusal by the old target does not hold the new one
    return true;
}

bool Session::HostClockSynced() const { return cfg_.host || (peers_[0].used && peers_[0].clock.Synced()); }
int64_t Session::HostOffsetUs() const { return cfg_.host || !peers_[0].used ? 0 : peers_[0].clock.OffsetUs(); }

// ---- N players: the host relays between guests (docs/v2/design/n-players.md s2) ------------------------------------------

void Session::ForwardState(uint8_t origin, const uint8_t* body, size_t n, uint64_t nowUs) {
    bool any = false;
    for (const Peer& q : peers_) if (q.used && q.verified && q.id != origin && q.id != 0) any = true;
    if (!any) return;
    Reader in(body, n);
    uint64_t stamp = 0; uint8_t count = 0;
    if (!ReadStateHead(in, stamp, count)) return;
    const uint32_t fseq = ++fwdSeq_;
    uint8_t buf[kMaxDatagram - kHeaderBytes];
    Writer w(buf, sizeof(buf));
    size_t off = BeginStateFwd(w, origin, fseq, stamp);
    uint8_t k = 0;
    auto flush = [&] {
        if (!k) return;
        EndCount(w, off, k);
        for (Peer& q : peers_) if (q.used && q.verified && q.id != origin && q.id != 0) SendTo(q, Type::StateFwd, buf, w.size(), nowUs);
        ++relay_.fwdStateDatagrams; relay_.fwdRecords += k;
        w = Writer(buf, sizeof(buf)); off = BeginStateFwd(w, origin, fseq, stamp); k = 0;
    };
    for (uint8_t i = 0; i < count; ++i) {
        Record rec;
        if (!ReadRecord(in, rec)) break;
        if (k == 255 || !AddRecord(w, rec)) { flush(); if (!AddRecord(w, rec)) break; }   // a record always fits a fresh body
        ++k;
    }
    flush();
}

bool Session::RouteRoom(uint8_t from, const Event& e) const {
    for (const Peer& q : peers_) {
        if (!q.used || !q.verified || !q.live || q.id == 0 || q.id == from) continue;   // a down target does not hold the others
        if ((e.dest == kAllPeers || e.dest == q.id) && q.out.Pending() >= ReliableTx::kWindow) return false;
    }
    return true;
}

void Session::Route(uint8_t from, const Event& in) {
    Event e = in;
    e.origin = e.dest = kNoPeer;
    if (in.dest == kAllPeers || in.dest == 0) { ++relay_.deliveredRouted; sink_->OnEvent(from, e); }   // the host is a target
    if (in.dest == 0) return;
    e.origin = from; e.dest = in.dest;   // the host names the origin: a guest cannot speak for another
    bool sent = false;
    for (Peer& q : peers_) {
        if (!q.used || !q.verified || q.id == 0 || q.id == from || (in.dest != kAllPeers && in.dest != q.id)) continue;
        if (q.out.Push(e)) { ++relay_.fwdEvents; sent = true; }   // RouteRoom checked the window before the accept
    }
    if (!sent && in.dest != kAllPeers) ++relay_.badRoute;   // a guest the host does not hold (it left meanwhile)
}

void Session::SendRoster(uint64_t nowUs) {
    RosterEntry e[kMaxPeers]; uint8_t n = 0;
    for (const Peer& q : peers_) if (q.used && q.verified && q.id != 0) e[n++] = RosterEntry{ q.id, (uint8_t)(q.live ? kRosterLive : 0), gen_[q.id] };
    uint8_t b[1 + 3 * kMaxPeers]; Writer w(b, sizeof(b)); WriteRoster(w, e, n);
    for (Peer& q : peers_) if (q.used && q.verified && q.id != 0) { SendTo(q, Type::Roster, b, w.size(), nowUs); ++relay_.rosterTx; }
    lastRosterUs_ = nowUs; rosterDirty_ = false;
}

void Session::ApplyRoster(const RosterEntry* e, uint8_t n) {
    bool listed[kMaxPeers] = {};
    const bool hostLive = peers_[0].used && peers_[0].live;
    for (uint8_t i = 0; i < n; ++i) {
        const uint8_t id = e[i].id;
        if (id == 0 || id >= kMaxPeers || id == self_) continue;
        listed[id] = true;
        Remote& m = remote_[id];
        const bool live = (e[i].flags & kRosterLive) && hostLive;
        if (m.known && m.gen != e[i].gen) DropRemote(id);   // that slot left and a new guest took it between rosters
        if (!m.known) {
            if (!live) continue;   // joined at the host but silent: it joins here once the host hears it
            m = Remote{}; m.known = true; m.live = true; m.gen = e[i].gen;
            sink_->OnPeer(id, true, session_);
        } else if (m.live != live) {
            m.live = live;
            sink_->OnLink(id, live, 0);
        }
    }
    for (uint8_t id = 1; id < kMaxPeers; ++id) if (remote_[id].known && !listed[id]) DropRemote(id);
}

void Session::DropRemote(uint8_t id) {
    if (id >= kMaxPeers || !remote_[id].known) return;
    remote_[id] = Remote{};
    lastLeave_ = "gone from the host's roster";
    sink_->OnPeer(id, false, session_);
}

void Session::RemotesDown() {
    for (uint8_t id = 1; id < kMaxPeers; ++id) {
        Remote& m = remote_[id];
        if (m.known && m.live) { m.live = false; sink_->OnLink(id, false, 0); }
    }
}

bool Session::Stats(uint8_t peer, PeerStats& o) const {
    if (peer >= kMaxPeers || !peers_[peer].used) return false;
    const Peer& p = peers_[peer];
    o.joined = true; o.live = p.live;
    o.rxDatagrams = p.rx; o.txDatagrams = p.tx; o.lost = p.lost; o.late = p.late; o.stale = p.stale; o.linkDowns = p.downs;
    o.pendingEvents = p.out.Pending(); o.resentEvents = p.out.Resent();
    o.rttUs = p.clock.RttUs(); o.offsetUs = p.clock.OffsetUs(); o.clockSynced = p.clock.Synced();
    o.levelAllUs = p.clock.LevelAllUs(); o.levelLowUs = p.clock.LevelLowUs(); o.slopePpm = p.clock.SlopePpm();
    return true;
}

}  // namespace v2::net

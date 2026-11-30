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

void Session::Leave(Peer& p) {
    if (!p.used) return;
    p.used = false;
    sink_->OnPeer(p.id, false, session_);
    if (!cfg_.host && p.id == 0) { self_ = kNoPeer; session_ = 0; lastHelloUs = 0; }   // the joiner says HELLO again
}

void Session::OnHello(uint64_t nowUs, const Addr& from, Reader& r) {
    Hello hl;
    if (!ReadHello(r, hl)) return;
    Peer* p = ByAddr(from);
    if (p && p->nonce != hl.nonce) { Leave(*p); p = nullptr; }   // the joiner restarted: its old session is gone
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
        sink_->OnPeer(p->id, true, session_);
    }
    Welcome wl; wl.nonce = hl.nonce; wl.peerId = p->id; wl.players = cfg_.players; wl.session = session_;
    uint8_t b[16]; Writer w(b, sizeof(b)); WriteWelcome(w, wl);
    SendTo(*p, Type::Welcome, b, w.size(), nowUs);   // also the answer to a repeated HELLO (its WELCOME was lost)
}

void Session::OnWelcome(uint64_t nowUs, const Addr& from, Reader& r) {
    Welcome wl;
    if (!ReadWelcome(r, wl) || wl.nonce != cfg_.nonce || wl.peerId == 0 || wl.peerId >= kMaxPeers || !wl.session) return;
    if (self_ != kNoPeer) {
        if (wl.session == session_ && wl.peerId == self_) return;   // a duplicate WELCOME
        Leave(peers_[0]);                                          // a new host session replaces the old one
    }
    self_ = wl.peerId; session_ = wl.session;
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
    if (!p.live) { p.live = true; sink_->OnLink(p.id, true, (uint32_t)((nowUs - p.lastRxUs) / 1000)); }
    p.lastRxUs = nowUs; ++p.rx;
    if (h.seq > p.rxSeqMax) { if (p.rxSeqMax && h.seq > p.rxSeqMax + 1) p.lost += h.seq - p.rxSeqMax - 1; p.rxSeqMax = h.seq; }
    else { ++p.late; if (p.lost) --p.lost; }   // reordered: it fills a gap counted as lost
    p.out.OnAck(h.evAck);
    switch (h.type) {
    case Type::Bye: Leave(p); return;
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
        for (uint8_t i = 0; i < count; ++i) { Record rec; if (!ReadRecord(r, rec)) break; sink_->OnRecord(p.id, stamp, rec); }
        return;
    }
    case Type::Events: {
        uint32_t first = 0; uint8_t count = 0;
        if (!ReadEventsHead(r, first, count)) return;
        for (uint8_t i = 0; i < count; ++i) {
            Event e;
            if (!ReadEvent(r, e)) break;
            if (p.in.Accept(first + i)) sink_->OnEvent(p.id, e);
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
    const bool live = nowUs - p.lastRxUs < kLinkDownUs;
    if (p.live && !live) {
        p.live = false; ++p.downs; p.downSinceUs = p.lastRxUs;
        sink_->OnLink(p.id, false, (uint32_t)((nowUs - p.lastRxUs) / 1000));
    }
    if (!p.live && nowUs - p.lastRxUs >= (cfg_.host ? kDropPeerUs : kRehelloUs)) { Leave(p); return; }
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
}

bool Session::PostEvent(uint8_t peer, const Event& e) {
    // All or nothing: a retry after "false" must not hand a second copy to the peers that took the first one.
    for (Peer& p : peers_)
        if (p.used && (peer == kAllPeers || p.id == peer) && p.out.Pending() >= ReliableTx::kWindow) return false;
    for (Peer& p : peers_)
        if (p.used && (peer == kAllPeers || p.id == peer)) p.out.Push(e);
    return true;   // no such peer: nothing to deliver
}

void Session::SendState(uint64_t nowUs, const uint8_t* body, size_t n) {
    for (Peer& p : peers_) if (p.used) SendTo(p, Type::State, body, n, nowUs);
}

void Session::Stop(uint64_t nowUs) {
    uint8_t b[4]; Writer w(b, sizeof(b)); WriteBye(w, Bye{ kByeQuit });
    for (Peer& p : peers_) if (p.used) { SendTo(p, Type::Bye, b, w.size(), nowUs); Leave(p); }
}

bool Session::Retarget(const Addr& host) {
    if (cfg_.host || self_ != kNoPeer) return false;
    cfg_.hostAddr = host;
    lastHelloUs = 0; helloHoldUntilUs_ = 0;   // say HELLO at once; a refusal by the old target does not hold the new one
    return true;
}

bool Session::HostClockSynced() const { return cfg_.host || (peers_[0].used && peers_[0].clock.Synced()); }
int64_t Session::HostOffsetUs() const { return cfg_.host || !peers_[0].used ? 0 : peers_[0].clock.OffsetUs(); }

bool Session::Stats(uint8_t peer, PeerStats& o) const {
    if (peer >= kMaxPeers || !peers_[peer].used) return false;
    const Peer& p = peers_[peer];
    o.joined = true; o.live = p.live;
    o.rxDatagrams = p.rx; o.txDatagrams = p.tx; o.lost = p.lost; o.late = p.late; o.stale = p.stale; o.linkDowns = p.downs;
    o.pendingEvents = p.out.Pending(); o.resentEvents = p.out.Resent();
    o.rttUs = p.clock.RttUs(); o.offsetUs = p.clock.OffsetUs(); o.clockSynced = p.clock.Synced();
    return true;
}

}  // namespace v2::net

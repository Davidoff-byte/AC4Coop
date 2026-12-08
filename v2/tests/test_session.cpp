#include "test.h"
#include "../net/session.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <memory>
#include <vector>

using namespace v2::net;

namespace {

struct Harness;

struct Node : SessionSink {
    Session  s;
    Addr     addr;
    Harness* h = nullptr;
    int64_t  base = 0;            // this node's local clock = sim time + base
    bool     alive = true;
    std::vector<uint64_t> stamps;
    std::vector<Event>    events;
    std::vector<uint8_t>  recPeers, evPeers;   // the peer each record / event was handed over as (N players: the origin)
    std::vector<uint32_t> recIds;
    int ups = 0, downs = 0, joins = 0, leaves = 0, sent = 0;
    int peerUps[kMaxPeers] = {}, peerDowns[kMaxPeers] = {}, peerJoins[kMaxPeers] = {}, peerLeaves[kMaxPeers] = {};
    uint32_t lastSession = 0;
    uint64_t Local(uint64_t sim) const { return (uint64_t)((int64_t)sim + base); }
    void Send(const Addr& to, const uint8_t* p, size_t n) override;
    void OnRecord(uint8_t peer, uint64_t stampUs, const Record& r) override { stamps.push_back(stampUs); recPeers.push_back(peer); recIds.push_back(r.netId); }
    void OnEvent(uint8_t peer, const Event& e) override { events.push_back(e); evPeers.push_back(peer); }
    void OnLink(uint8_t peer, bool up, uint32_t) override { (up ? ups : downs)++; if (peer < kMaxPeers) (up ? peerUps : peerDowns)[peer]++; }
    void OnPeer(uint8_t peer, bool joined, uint32_t sess) override {
        (joined ? joins : leaves)++; lastSession = sess;
        if (peer < kMaxPeers) (joined ? peerJoins : peerLeaves)[peer]++;
    }
};

struct Harness {
    Rng rng{ 77 };
    unsigned lossPct = 0;
    uint64_t latUs = 1000, jitterUs = 0;
    bool blackout = false;
    Addr deaf{};                  // datagrams to this address are lost (one node hears nothing)
    Addr watch{};                 // datagrams to this address are counted (a spoof victim)
    unsigned watched = 0;
    int dropType = 0;             // datagrams of this type (header byte 7) are lost; 0 none
    Addr dropTypeTo{};            // ... only those to this address (port 0: to anyone)
    uint64_t now = 0;
    unsigned typeCount[16] = {};  // datagrams sent by type (header byte 7)
    unsigned routedEvents = 0;    // EVENTS datagrams carrying a routed event (len's top bit)
    std::vector<Node*> nodes;
    struct D { uint64_t at; Addr from, to; std::vector<uint8_t> b; };
    std::deque<D> q;
    void Route(const Addr& from, const Addr& to, const uint8_t* p, size_t n) {
        if (n >= kHeaderBytes && p[7] < 16) ++typeCount[p[7]];
        if (n >= kHeaderBytes + kEventsHead && p[7] == (uint8_t)Type::Events) {   // walk the events: any routed one?
            Reader r(p + kHeaderBytes, n - kHeaderBytes); uint32_t f = 0; uint8_t c = 0;
            if (ReadEventsHead(r, f, c)) for (uint8_t i = 0; i < c; ++i) { Event e; if (!ReadEvent(r, e)) break; if (e.Routed()) { ++routedEvents; break; } }
        }
        if (watch.port && to == watch) ++watched;
        if (dropType && n >= kHeaderBytes && p[7] == dropType && (!dropTypeTo.port || to == dropTypeTo)) return;
        if (blackout || (deaf.port && to == deaf) || rng.Chance(lossPct)) return;
        D d{ now + latUs + rng.Below((unsigned)jitterUs + 1), from, to, std::vector<uint8_t>(p, p + n) };
        auto it = q.begin();
        while (it != q.end() && it->at <= d.at) ++it;
        q.insert(it, std::move(d));
    }
    void Step(uint64_t us = 1000) {
        now += us;
        while (!q.empty() && q.front().at <= now) {
            D d = std::move(q.front()); q.pop_front();
            for (Node* n : nodes) if (n->alive && n->addr == d.to) n->s.OnDatagram(n->Local(now), d.from, d.b.data(), d.b.size());
        }
        for (Node* n : nodes) if (n->alive) n->s.Poll(n->Local(now));
    }
    void Run(uint64_t us) { for (uint64_t t = 0; t < us; t += 1000) Step(); }
};

void Node::Send(const Addr& to, const uint8_t* p, size_t n) { ++sent; h->Route(addr, to, p, n); }

const Addr kHost{ 0x7F000001, 47801 }, kJoin{ 0x7F000001, 47802 }, kThird{ 0x7F000001, 47803 };

std::unique_ptr<Node> MakeNode(Harness& h, const Addr& a, bool host, uint32_t nonce, int64_t base, uint8_t players = 2) {
    auto n = std::make_unique<Node>();
    n->addr = a; n->h = &h; n->base = base;
    SessionConfig c; c.host = host; c.hostAddr = kHost; c.players = players; c.nonce = nonce; c.build = 0x18E4A65E;
    n->s.Start(c, n.get(), n->Local(h.now));
    h.nodes.push_back(n.get());
    return n;
}

Event Ev(uint32_t i) { Event e; e.type = 1; e.netId = i; e.len = 4; memcpy(e.data, &i, 4); return e; }

bool InOrder(const std::vector<Event>& v, uint32_t n) {
    if (v.size() != n) return false;
    for (uint32_t i = 0; i < n; ++i) if (v[i].netId != i + 1) return false;
    return true;
}

}  // namespace

TEST(session_handshake) {
    Harness h;
    auto host = MakeNode(h, kHost, true, 111, 0);
    auto join = MakeNode(h, kJoin, false, 222, 5000000);
    h.Run(300000);
    CHECK(join->s.Joined() && join->s.SelfId() == 1 && host->joins == 1 && join->joins == 1);
    CHECK(join->lastSession == host->s.SessionId() && host->s.SessionId() != 0);
    CHECK(join->s.HostClockSynced() && llabs(join->s.HostOffsetUs() - (-5000000)) <= 1000);
}

TEST(session_link_stable_10min_lossy) {
    // 10 simulated minutes at 2 % loss, 30 ms +- 10 ms: no false link drop, clock p95 <= 2 ms, events exact.
    Harness h; h.lossPct = 2; h.latUs = 30000; h.jitterUs = 10000;
    auto host = MakeNode(h, kHost, true, 1, 0);
    auto join = MakeNode(h, kJoin, false, 2, -77777777);
    h.Run(1000000);
    CHECK(join->s.Joined());
    std::vector<double> err;
    uint32_t sentA = 0, sentB = 0;
    for (uint64_t t = 0; t < 600ull * 1000000; t += 1000) {
        if (t % 20000 == 0) { host->s.PostEvent(kAllPeers, Ev(++sentA)); join->s.PostEvent(0, Ev(++sentB)); }   // 50/s each way
        if (t % 33000 == 0) {   // ~30 Hz state from the host
            uint8_t body[64]; Writer w(body, sizeof(body));
            const size_t off = BeginState(w, h.now); Record r; r.netId = 1; r.len = 8; AddRecord(w, r); EndCount(w, off, 1);
            host->s.SendState(host->Local(h.now), body, w.size());
        }
        h.Step();
        if (t % 100000 == 0 && join->s.HostClockSynced()) err.push_back(fabs((double)join->s.HostOffsetUs() - 77777777.0));
    }
    h.Run(2000000);   // drain
    CHECK(host->downs == 0 && join->downs == 0);
    std::sort(err.begin(), err.end());
    const double p95 = err[(size_t)(err.size() * 0.95)];
    CHECK(p95 <= 2000);
    CHECK(InOrder(join->events, sentA) && InOrder(host->events, sentB));
    bool mono = true;
    for (size_t i = 1; i < join->stamps.size(); ++i) if (join->stamps[i] <= join->stamps[i - 1]) mono = false;
    CHECK(mono && join->stamps.size() > 15000);
    PeerStats st{}; CHECK(join->s.Stats(0, st));
    std::printf("  10 min: downs %d/%d, clock p95 %.0f us, rtt %u us, lost %llu, late %llu, stale %llu, resent %llu\n",
                host->downs, join->downs, p95, st.rttUs, (unsigned long long)st.lost, (unsigned long long)st.late,
                (unsigned long long)st.stale,
                (unsigned long long)st.resentEvents);
}

TEST(session_outage_recovers) {
    Harness h; h.latUs = 5000;
    auto host = MakeNode(h, kHost, true, 1, 0);
    auto join = MakeNode(h, kJoin, false, 2, 0);
    h.Run(500000);
    h.blackout = true;
    for (uint32_t i = 1; i <= 20; ++i) { host->s.PostEvent(kAllPeers, Ev(i)); h.Run(50000); }   // 1 s of events into the void
    h.Run(500000);
    h.blackout = false;
    h.Run(2000000);
    CHECK(host->downs == 1 && join->downs == 1 && host->ups == 1 && join->ups == 1);
    CHECK(host->leaves == 0 && join->leaves == 0);          // 1.5 s < re-HELLO (2 s) and drop (10 s)
    CHECK(InOrder(join->events, 20));
}

TEST(session_host_restart) {
    Harness h; h.latUs = 2000;
    auto host = MakeNode(h, kHost, true, 1, 0);
    auto join = MakeNode(h, kJoin, false, 2, 0);
    h.Run(500000);
    const uint32_t first = host->s.SessionId();
    host->alive = false;                                     // the host process goes away
    h.Run(3000000);
    CHECK(join->downs == 1 && join->leaves == 1 && !join->s.Joined());
    auto host2 = MakeNode(h, kHost, true, 99, 0);            // a new host process on the same port
    h.Run(1000000);
    CHECK(join->s.Joined() && join->joins == 2 && join->lastSession == host2->s.SessionId() && first != host2->s.SessionId());
}

TEST(session_full_refuses) {
    Harness h;
    auto host = MakeNode(h, kHost, true, 1, 0, 2);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    h.Run(300000);
    auto b = MakeNode(h, kThird, false, 3, 0);
    h.Run(3000000);
    CHECK(a->s.Joined() && !b->s.Joined() && b->s.Refused() >= 1 && host->joins == 1);
    CHECK(b->s.Refused() <= 3);                             // HELLO backs off to every 2 s after a refusal
}

TEST(session_post_all_or_nothing) {
    Harness h; h.blackout = true;                            // nothing gets acked
    auto host = MakeNode(h, kHost, true, 1, 0, 3);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    auto b = MakeNode(h, kThird, false, 3, 0);
    h.blackout = false; h.Run(300000); h.blackout = true;
    CHECK(a->s.Joined() && b->s.Joined());
    CHECK(host->s.PostEvent(1, Ev(1)));                      // peer 1 holds one more than peer 2
    uint32_t n = 0;
    while (host->s.PostEvent(kAllPeers, Ev(2))) ++n;
    CHECK(n == ReliableTx::kWindow - 1);                     // stops when peer 1 is full; peer 2 got no extra copy
    PeerStats s1{}, s2{}; host->s.Stats(1, s1); host->s.Stats(2, s2);
    CHECK(s1.pendingEvents == ReliableTx::kWindow && s2.pendingEvents == ReliableTx::kWindow - 1);
    CHECK(host->s.PostEvent(5, Ev(3)));                      // no such peer: nothing to deliver
}

TEST(session_joiner_restart_same_port) {
    Harness h;
    auto host = MakeNode(h, kHost, true, 1, 0);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    h.Run(300000);
    a->alive = false;
    auto a2 = MakeNode(h, kJoin, false, 3, 0);              // a new joiner process on the old address
    h.Run(500000);
    CHECK(a2->s.Joined() && a2->s.SelfId() == 1 && host->joins == 2 && host->leaves == 1);
}

TEST(session_idle_joiner_sends_nothing) {
    // Lobby: Mode=join with an invalid JoinCode starts the joiner with no host address. It must stay silent (nothing
    // sent anywhere) and never join; the control joiner with an address joins in the same time.
    Harness h;
    auto host = MakeNode(h, kHost, true, 1, 0);
    auto idle = std::make_unique<Node>();
    idle->addr = kJoin; idle->h = &h;
    SessionConfig c; c.host = false; c.hostAddr = Addr{}; c.nonce = 2;
    idle->s.Start(c, idle.get(), h.now);
    h.nodes.push_back(idle.get());
    h.Run(3000000);
    CHECK(idle->sent == 0 && !idle->s.Joined() && host->joins == 0);
    auto ctl = MakeNode(h, kThird, false, 3, 0);
    h.Run(300000);
    CHECK(ctl->sent > 0 && ctl->s.Joined() && host->joins == 1 && idle->sent == 0);
}

TEST(session_retarget_joins) {
    // Lobby F8: an idle joiner (and one saying HELLO to a wrong address) is pointed at the host and joins; a joined
    // joiner and a host refuse a retarget.
    Harness h;
    auto host = MakeNode(h, kHost, true, 1, 0, 3);
    auto idle = std::make_unique<Node>();
    idle->addr = kJoin; idle->h = &h;
    SessionConfig c; c.host = false; c.nonce = 2;
    idle->s.Start(c, idle.get(), h.now);
    h.nodes.push_back(idle.get());
    h.Run(1000000);
    CHECK(idle->sent == 0 && !idle->s.Joined());
    CHECK(idle->s.Retarget(kHost));
    h.Run(300000);
    CHECK(idle->s.Joined() && idle->s.SelfId() == 1 && host->joins == 1);
    CHECK(!idle->s.Retarget(kThird));                       // joined: refused, still joined to the host
    CHECK(!host->s.Retarget(kJoin));                        // a host has no target
    auto lost = std::make_unique<Node>();                   // HELLO to nobody (a wrong code), then the right one
    lost->addr = kThird; lost->h = &h;
    SessionConfig c2; c2.host = false; c2.nonce = 3; c2.hostAddr = Addr{ 0x7F000001, 40000 };
    lost->s.Start(c2, lost.get(), h.now);
    h.nodes.push_back(lost.get());
    h.Run(1000000);
    CHECK(lost->sent > 0 && !lost->s.Joined());
    CHECK(lost->s.Retarget(kHost));
    h.Run(300000);
    CHECK(lost->s.Joined() && lost->s.SelfId() == 2 && host->joins == 2 && idle->s.Joined());
}

// ---- N players: the host relays between guests (docs/v2/design/n-players.md s2) ---------------------------------------

namespace {

const Addr kFourth{ 0x7F000001, 47804 };

Event EvT(uint16_t type, uint32_t i) { Event e = Ev(i); e.type = type; return e; }

// The events of one type, in arrival order, with the peer each came as.
std::vector<std::pair<uint8_t, uint32_t>> Stream(const Node& n, uint16_t type) {
    std::vector<std::pair<uint8_t, uint32_t>> v;
    for (size_t i = 0; i < n.events.size(); ++i) if (n.events[i].type == type) v.push_back({ n.evPeers[i], n.events[i].netId });
    return v;
}
bool StreamExact(const Node& n, uint16_t type, uint8_t from, uint32_t count) {
    const auto v = Stream(n, type);
    if (v.size() != count) return false;
    for (uint32_t i = 0; i < count; ++i) if (v[i].first != from || v[i].second != i + 1) return false;
    return true;
}

void SendRecs(Node& n, Harness& h, uint32_t firstId, int count, uint8_t len) {
    uint8_t body[kMaxDatagram - kHeaderBytes]; Writer w(body, sizeof(body));
    const size_t off = BeginState(w, h.now);
    uint8_t k = 0;
    for (int i = 0; i < count; ++i) { Record r; r.netId = firstId + i; r.kind = 2; r.len = len; r.data[0] = (uint8_t)i; if (!AddRecord(w, r)) break; ++k; }
    EndCount(w, off, k);
    n.s.SendState(n.Local(h.now), body, w.size());
}

}  // namespace

TEST(session_relay_three_join_roster) {
    Harness h;
    auto host = MakeNode(h, kHost, true, 1, 0, 3);
    auto a = MakeNode(h, kJoin, false, 2, 1000);
    h.Run(300000);
    auto b = MakeNode(h, kThird, false, 3, -2000);
    h.Run(500000);
    CHECK(a->s.SelfId() == 1 && b->s.SelfId() == 2 && host->joins == 2);
    CHECK(host->s.Relay() && a->s.Relay() && b->s.Relay());
    CHECK(a->s.RemoteKnown(2) && b->s.RemoteKnown(1) && !a->s.RemoteKnown(1) && !b->s.RemoteKnown(2));
    CHECK(a->peerJoins[0] == 1 && a->peerJoins[2] == 1 && b->peerJoins[0] == 1 && b->peerJoins[1] == 1);
    CHECK(a->peerDowns[2] == 0 && b->peerDowns[1] == 0 && a->downs == 0 && b->downs == 0);
    CHECK(h.typeCount[(int)Type::Roster] > 0 && host->s.Relayed().rosterTx > 0 && a->s.Relayed().rosterRx > 0);
}

TEST(session_relay_state_and_events_lossy) {
    // 60 simulated s at 5 % loss, 20 +- 10 ms per hop, three guests: every guest's records reach the others (newest wins,
    // never older after newer) and every event stream arrives exactly once, in order, as its origin.
    Harness h; h.lossPct = 5; h.latUs = 20000; h.jitterUs = 10000;
    auto host = MakeNode(h, kHost, true, 1, 0, 4);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    auto b = MakeNode(h, kThird, false, 3, 0);
    auto c = MakeNode(h, kFourth, false, 4, 0);
    h.Run(2000000);
    CHECK(a->s.RemoteKnown(2) && a->s.RemoteKnown(3) && b->s.RemoteKnown(1) && c->s.RemoteKnown(1) && c->s.RemoteKnown(2));
    uint32_t nA = 0, nB = 0, nH = 0, nC = 0, recs = 0;
    for (uint64_t t = 0; t < 60ull * 1000000; t += 1000) {
        if (t % 20000 == 0) { SendRecs(*a, h, 0x01000000u + (++recs), 1, 16); b->s.PostEvent(kAllPeers, EvT(11, ++nB)); }
        if (t % 50000 == 0) a->s.PostEvent(2, EvT(12, ++nA));            // directed: guest 1 -> guest 2 only
        if (t % 40000 == 0) host->s.PostEvent(kAllPeers, EvT(13, ++nH));
        if (t % 70000 == 0) c->s.PostEvent(0, EvT(14, ++nC));            // to the host only: never relayed
        h.Step();
    }
    h.Run(3000000);
    CHECK(StreamExact(*host, 11, 2, nB) && StreamExact(*a, 11, 2, nB) && StreamExact(*c, 11, 2, nB) && Stream(*b, 11).empty());
    CHECK(StreamExact(*b, 12, 1, nA) && Stream(*host, 12).empty() && Stream(*c, 12).empty());
    CHECK(StreamExact(*a, 13, 0, nH) && StreamExact(*b, 13, 0, nH) && StreamExact(*c, 13, 0, nH));
    CHECK(StreamExact(*host, 14, 3, nC) && Stream(*a, 14).empty() && Stream(*b, 14).empty());
    for (Node* n : { b.get(), c.get(), host.get() }) {
        uint32_t got = 0, last = 0; bool mono = true, fromA = true;
        for (size_t i = 0; i < n->recIds.size(); ++i) {
            if (n->recIds[i] < 0x01000000u) continue;
            ++got; if (n->recIds[i] <= last) mono = false; last = n->recIds[i];
            if (n->recPeers[i] != 1) fromA = false;
        }
        CHECK(mono && fromA && got >= recs * 85 / 100);   // two hops of 5 % loss for the guests
    }
    CHECK(a->peerDowns[2] == 0 && a->peerDowns[3] == 0 && b->peerDowns[1] == 0 && c->peerDowns[1] == 0);
    const RelayStats& rs = host->s.Relayed();
    std::printf("  relay 60 s: fwd datagrams %llu records %llu events %llu held %llu; guest b stale %llu unknown %llu\n",
                (unsigned long long)rs.fwdStateDatagrams, (unsigned long long)rs.fwdRecords, (unsigned long long)rs.fwdEvents,
                (unsigned long long)rs.heldEvents, (unsigned long long)b->s.Relayed().staleFwd, (unsigned long long)b->s.Relayed().unknownFwd);
}

TEST(session_relay_backpressure_never_drops) {
    // Guest 2 hears nothing for 1.5 s while guest 1 broadcasts 600 events: the host's window to guest 2 fills, the host
    // holds guest 1's events unacked (guest 1's own window fills: PostEvent says false), and after the gap every event
    // reaches both, once, in order.
    Harness h; h.latUs = 2000;
    auto host = MakeNode(h, kHost, true, 1, 0, 3);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    auto b = MakeNode(h, kThird, false, 3, 0);
    h.Run(500000);
    uint32_t sent = 0, refused = 0;
    auto post = [&] { while (sent < 600) { if (a->s.PostEvent(kAllPeers, Ev(sent + 1))) ++sent; else { ++refused; break; } } };
    h.deaf = kThird;
    for (int i = 0; i < 1500; ++i) { post(); h.Step(); }
    CHECK(sent < 600 && refused > 0 && host->s.Relayed().heldEvents > 0);
    h.deaf = Addr{};
    for (int i = 0; i < 6000; ++i) { post(); h.Step(); }
    CHECK(sent == 600 && InOrder(host->events, 600) && InOrder(b->events, 600));
    CHECK(b->peerLeaves[0] == 0 && host->leaves == 0);   // 1.5 s < re-HELLO (2 s) and drop (10 s)
}

TEST(session_relay_split_state) {
    // A full STATE body does not fit a STATEFWD datagram with its 5 extra bytes: the host splits it, both pieces carry
    // one fseq, and the other guest takes every record.
    Harness h;
    auto host = MakeNode(h, kHost, true, 1, 0, 3);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    auto b = MakeNode(h, kThird, false, 3, 0);
    h.Run(500000);
    uint8_t body[kMaxDatagram - kHeaderBytes]; Writer w(body, sizeof(body));
    const size_t off = BeginState(w, h.now);
    for (int i = 0; i < 4; ++i) { Record r; r.netId = 0x01000100u + i; r.kind = 2; r.len = 240; CHECK(AddRecord(w, r)); }
    Record last; last.netId = 0x01000104u; last.kind = 2; last.len = (uint8_t)(175 - (1200 - kMaxDatagram)); CHECK(AddRecord(w, last));   // fills the body exactly (175 at the old 1200 cap)
    EndCount(w, off, 5);
    CHECK(w.size() == sizeof(body));
    a->s.SendState(a->Local(h.now), body, w.size());
    h.Run(100000);
    std::vector<uint32_t> got;
    for (size_t i = 0; i < b->recIds.size(); ++i) if (b->recIds[i] >= 0x01000100u && b->recIds[i] <= 0x01000104u && b->recPeers[i] == 1) got.push_back(b->recIds[i]);
    CHECK(got.size() == 5 && host->s.Relayed().fwdStateDatagrams == 2 && b->s.Relayed().staleFwd == 0);
}

TEST(session_relay_leave_rejoin) {
    Harness h;
    auto host = MakeNode(h, kHost, true, 1, 0, 3);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    auto b = MakeNode(h, kThird, false, 3, 0);
    h.Run(500000);
    b->s.Stop(b->Local(h.now)); b->alive = false;
    h.Run(300000);
    CHECK(a->peerLeaves[2] == 1 && !a->s.RemoteKnown(2) && a->peerLeaves[0] == 0);
    auto b2 = MakeNode(h, kThird, false, 33, 0);
    h.Run(500000);
    CHECK(b2->s.SelfId() == 2 && a->peerJoins[2] == 2 && a->s.RemoteKnown(2) && b2->s.RemoteKnown(1));
    // a restart inside one roster period (same address, new process): the slot's join counter tells the others
    b2->alive = false;
    auto b3 = MakeNode(h, kThird, false, 44, 0);
    h.Run(500000);
    CHECK(b3->s.SelfId() == 2 && a->peerLeaves[2] == 2 && a->peerJoins[2] == 3 && a->s.RemoteKnown(2));
    // the host goes: the guests lose each other too
    host->alive = false;
    h.Run(3000000);
    CHECK(!a->s.Joined() && !a->s.RemoteKnown(2) && a->peerLeaves[2] == 3 && a->peerLeaves[0] == 1);
}

TEST(session_relay_host_gap_marks_guests_down) {
    Harness h; h.latUs = 3000;
    auto host = MakeNode(h, kHost, true, 1, 0, 3);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    auto b = MakeNode(h, kThird, false, 3, 0);
    h.Run(500000);
    h.blackout = true; h.Run(1000000); h.blackout = false;
    h.Run(1000000);
    CHECK(a->peerDowns[2] == 1 && a->peerUps[2] == 1 && a->peerLeaves[2] == 0 && b->peerDowns[1] == 1 && b->peerUps[1] == 1);
    CHECK(a->s.RemoteKnown(2) && b->s.RemoteKnown(1));
}

TEST(session_relay_off_for_two_slots) {
    // Players=2 (the default): no STATEFWD, no ROSTER, no routed event on the wire; a guest's kAllPeers event is a plain
    // one to the host, and an event for an unknown peer goes nowhere, as before the relay existed.
    Harness h;
    auto host = MakeNode(h, kHost, true, 1, 0, 2);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    h.Run(300000);
    CHECK(!host->s.Relay() && !a->s.Relay());
    a->s.PostEvent(kAllPeers, Ev(1));
    CHECK(a->s.PostEvent(5, Ev(2)));
    host->s.PostEvent(kAllPeers, Ev(1));
    SendRecs(*a, h, 0x01000001u, 2, 8);
    h.Run(500000);
    CHECK(h.typeCount[(int)Type::StateFwd] == 0 && h.typeCount[(int)Type::Roster] == 0 && h.routedEvents == 0);
    CHECK(InOrder(host->events, 1) && host->evPeers[0] == 1 && InOrder(a->events, 1) && a->evPeers[0] == 0);
    CHECK(host->recIds.size() == 2 && host->recPeers[0] == 1);
}

// ---- review 2026-12-05 (v2/net findings 2-6): each test fails without its fix ------------------------------------------

namespace {
std::vector<uint8_t> RawHello(uint32_t nonce) {
    uint8_t b[64]; Writer w(b, sizeof(b));
    Header hd; hd.type = Type::Hello; WriteHeader(w, hd);
    Hello hl; hl.nonce = nonce; WriteHello(w, hl);
    return std::vector<uint8_t>(b, b + w.size());
}
std::vector<uint8_t> RawWelcome(uint32_t nonce, uint8_t peerId, uint32_t session) {
    uint8_t b[64]; Writer w(b, sizeof(b));
    Header hd; hd.type = Type::Welcome; hd.sender = 0; WriteHeader(w, hd);
    Welcome wl; wl.nonce = nonce; wl.peerId = peerId; wl.players = 2; wl.session = session; WriteWelcome(w, wl);
    return std::vector<uint8_t>(b, b + w.size());
}
}  // namespace

TEST(session_spoofed_hello_gets_only_welcome) {
    // Finding 2: a HELLO from an address that never answers (a spoofed victim) gets its WELCOME and nothing else: no
    // pings, no state, no roster; the slot is freed after 2 s and modules never hear of it.
    Harness h;
    auto host = MakeNode(h, kHost, true, 1, 0, 3);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    h.Run(300000);
    const Addr victim{ 0x0A000009, 5555 };
    h.watch = victim;
    const auto hello = RawHello(0xBADC0DE);
    h.Route(victim, kHost, hello.data(), hello.size());
    for (int i = 0; i < 100; ++i) {   // 10 s with the host streaming state to its peers
        uint8_t body[64]; Writer w(body, sizeof(body));
        const size_t off = BeginState(w, h.now); Record r; r.netId = 1; r.len = 8; AddRecord(w, r); EndCount(w, off, 1);
        host->s.SendState(host->Local(h.now), body, w.size());
        host->s.PostEvent(kAllPeers, Ev(i + 1));
        h.Run(100000);
    }
    CHECK(h.watched == 1);                                   // the one WELCOME
    CHECK(host->joins == 1 && host->peerJoins[2] == 0 && host->leaves == 0);
    CHECK(a->s.Joined() && !a->s.RemoteKnown(2));            // the roster never named the fake joiner
    PeerStats st{}; CHECK(!host->s.Stats(2, st) || !st.joined);
}

TEST(session_outage_3s_reliable_recovers) {
    // Finding 3: an outage longer than re-HELLO (2 s) and shorter than the host's drop (10 s), after events both ways:
    // the joiner leaves and rejoins, the host takes the rejoin as a new join, and events flow both ways again.
    Harness h; h.latUs = 5000;
    auto host = MakeNode(h, kHost, true, 1, 0);
    auto join = MakeNode(h, kJoin, false, 2, 0);
    h.Run(500000);
    for (uint32_t i = 1; i <= 50; ++i) { host->s.PostEvent(kAllPeers, Ev(i)); join->s.PostEvent(0, Ev(i)); h.Run(10000); }
    h.Run(500000);
    CHECK(InOrder(join->events, 50) && InOrder(host->events, 50));
    h.blackout = true; h.Run(3000000); h.blackout = false;
    h.Run(2000000);
    CHECK(join->s.Joined() && join->joins == 2 && host->joins == 2 && host->leaves == 1);
    join->events.clear(); host->events.clear();
    for (uint32_t i = 1; i <= 20; ++i) { host->s.PostEvent(kAllPeers, Ev(i)); join->s.PostEvent(0, Ev(i)); h.Run(10000); }
    h.Run(1000000);
    CHECK(InOrder(join->events, 20) && InOrder(host->events, 20));
}

TEST(session_relay_event_waits_for_roster) {
    // Finding 4: guest B learns guest A from the roster; while every roster to B is lost, A's routed events wait unacked
    // at B (the host sends them again) and arrive once a roster gets through (here after 1 s).
    Harness h; h.latUs = 2000;
    auto host = MakeNode(h, kHost, true, 1, 0, 3);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    h.Run(300000);
    h.dropType = (int)Type::Roster; h.dropTypeTo = kThird;
    auto b = MakeNode(h, kThird, false, 3, 0);
    h.Run(300000);
    CHECK(b->s.Joined() && !b->s.RemoteKnown(1));
    for (uint32_t i = 1; i <= 10; ++i) { a->s.PostEvent(kAllPeers, EvT(7, i)); h.Run(50000); }
    h.Run(300000);
    CHECK(Stream(*b, 7).empty());
    h.dropType = 0;
    h.Run(1000000);
    CHECK(b->s.RemoteKnown(1) && StreamExact(*b, 7, 1, 10));
}

TEST(session_down_guest_does_not_stall_others) {
    // Finding 5: guest B goes away; the host's events to everyone keep reaching guest A past B's full window.
    Harness h; h.latUs = 2000;
    auto host = MakeNode(h, kHost, true, 1, 0, 3);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    auto b = MakeNode(h, kThird, false, 3, 0);
    h.Run(500000);
    b->alive = false;
    h.Run(600000);                                            // B is down at the host (> 500 ms)
    uint32_t posted = 0;
    for (uint32_t i = 1; i <= 400; ++i) { if (host->s.PostEvent(kAllPeers, Ev(i))) ++posted; h.Run(5000); }
    h.Run(500000);
    CHECK(posted == 400 && InOrder(a->events, 400));         // before the fix: stuck at B's 256 until the 10 s drop
}

TEST(session_welcome_only_from_the_host) {
    // Finding 6: a WELCOME with our nonce from another address is ignored; the real host's WELCOME joins.
    Harness h;
    h.deaf = kJoin;                                           // the joiner hears nothing yet
    auto host = MakeNode(h, kHost, true, 1, 0);
    auto join = MakeNode(h, kJoin, false, 222, 0);
    h.Run(300000);
    h.deaf = Addr{};
    const auto w = RawWelcome(222, 1, 0x1234567);
    join->s.OnDatagram(join->Local(h.now), kThird, w.data(), w.size());
    CHECK(!join->s.Joined() || join->s.SessionId() != 0x1234567);
    h.Run(500000);
    CHECK(join->s.Joined() && join->s.SessionId() == host->s.SessionId());
}

// Two-machine run 2 (host log 5084, 2026-12-07): the host logged "peer 1 left" 3x with no "link down" before it, and
// answered the guest's HELLOs for 19-68 s. The one-way loss host -> guest reproduces that signature, and the host now
// names the cause; a BYE and a restarted joiner are named too.
TEST(session_leave_reason_one_way_loss) {
    Harness h; h.latUs = 5000;
    auto host = MakeNode(h, kHost, true, 1, 0);
    auto join = MakeNode(h, kJoin, false, 2, 0);
    h.Run(500000);
    h.deaf = kJoin;                                          // the guest hears nothing; the host hears the guest
    h.Run(3000000);
    CHECK(host->leaves == 1 && host->downs == 0);           // the run-2 signature: left, never down
    CHECK(strstr(host->s.LastLeave(), "HELLO again") != nullptr);
    CHECK(!join->s.Joined());
    h.deaf = Addr{};
    h.Run(2000000);
    CHECK(join->s.Joined() && host->joins == 2);
}

TEST(session_leave_reason_bye_and_restart) {
    Harness h;
    auto host = MakeNode(h, kHost, true, 1, 0);
    auto a = MakeNode(h, kJoin, false, 2, 0);
    h.Run(300000);
    a->alive = false;
    auto a2 = MakeNode(h, kJoin, false, 3, 0);              // a new process on the old address
    h.Run(500000);
    CHECK(host->leaves == 1 && strstr(host->s.LastLeave(), "new nonce") != nullptr);
    a2->s.Stop(a2->Local(h.now));
    h.Run(100000);
    CHECK(host->leaves == 2 && strstr(host->s.LastLeave(), "BYE quit") != nullptr);
}

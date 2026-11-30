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
    int ups = 0, downs = 0, joins = 0, leaves = 0, sent = 0;
    uint32_t lastSession = 0;
    uint64_t Local(uint64_t sim) const { return (uint64_t)((int64_t)sim + base); }
    void Send(const Addr& to, const uint8_t* p, size_t n) override;
    void OnRecord(uint8_t, uint64_t stampUs, const Record&) override { stamps.push_back(stampUs); }
    void OnEvent(uint8_t, const Event& e) override { events.push_back(e); }
    void OnLink(uint8_t, bool up, uint32_t) override { (up ? ups : downs)++; }
    void OnPeer(uint8_t, bool joined, uint32_t sess) override { (joined ? joins : leaves)++; lastSession = sess; }
};

struct Harness {
    Rng rng{ 77 };
    unsigned lossPct = 0;
    uint64_t latUs = 1000, jitterUs = 0;
    bool blackout = false;
    uint64_t now = 0;
    std::vector<Node*> nodes;
    struct D { uint64_t at; Addr from, to; std::vector<uint8_t> b; };
    std::deque<D> q;
    void Route(const Addr& from, const Addr& to, const uint8_t* p, size_t n) {
        if (blackout || rng.Chance(lossPct)) return;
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

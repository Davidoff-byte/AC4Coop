#include "test.h"
#include "../eosbridge/redundancy.h"

#include <algorithm>
#include <vector>

namespace {
// A relay that loses packets in short bursts (two-state: good -> bad with pBadPct/1000 per packet, bad lasts ~runLen
// packets on average and loses everything), plus 0..jitterMs of delay per packet. 84 Hz for `seconds`.
struct Sim { uint64_t sent, delivered, passedTwice, firstLostTruth; red::Rx rx; red::Tx tx; };
Sim RunRelay(unsigned seed, unsigned pBadPermille, unsigned runLen, unsigned jitterMs, double seconds, bool redundant) {
    Rng rng(seed);
    Sim s{};
    struct Pkt { double at; uint32_t seq; bool copy; };
    std::vector<Pkt> wire;
    bool bad = false;
    auto lost = [&] {   // one draw per packet put on the wire, in send order
        if (bad) { if (rng.Below(runLen) == 0) bad = false; return true; }
        if (rng.Below(1000) < pBadPermille) { bad = true; return true; }
        return false;
    };
    std::vector<uint8_t> passed;   // per sequence number: times passed on
    std::vector<bool> firstLost;
    uint8_t buf[red::kMaxPacket];
    const uint8_t payload[200] = {};
    const double step = 1000.0 / 84.0;
    for (double now = 0; now < seconds * 1000.0; now += step) {
        const uint32_t n = s.tx.First(payload, sizeof(payload), now, buf);
        CHECK(n == red::kHeader + sizeof(payload));
        uint32_t seq; bool copy; red::GetHeader(buf, &seq, &copy);
        ++s.sent; passed.push_back(0);
        const bool l = lost(); firstLost.push_back(l);
        if (!l) wire.push_back({ now + rng.Below(jitterMs + 1), seq, false });
        while (const red::Tx::Item* it = s.tx.Due(now)) {
            red::GetHeader(it->data, &seq, &copy);
            CHECK(copy);
            if (redundant && !lost()) wire.push_back({ now + rng.Below(jitterMs + 1), seq, true });
        }
    }
    std::stable_sort(wire.begin(), wire.end(), [](const Pkt& a, const Pkt& b) { return a.at < b.at; });
    for (const Pkt& p : wire) if (s.rx.Accept(p.seq, p.copy)) ++passed[p.seq];
    for (size_t i = 0; i < passed.size(); ++i) { s.delivered += passed[i] > 0; s.passedTwice += passed[i] > 1; s.firstLostTruth += firstLost[i]; }
    return s;
}
}  // namespace

TEST(redundancy_header_roundtrip) {
    uint8_t b[4];
    for (uint32_t s : { 0u, 1u, 0x7FFFFFFFu, 123456789u }) for (bool c : { false, true }) {
        red::PutHeader(b, s, c); uint32_t s2; bool c2; red::GetHeader(b, &s2, &c2);
        CHECK(s2 == s && c2 == c);
    }
}

// K2-like relay: ~5-6 % per-packet loss in runs of ~2 packets (~25 ms), 0-20 ms jitter. Redundancy must bring the loss
// under 1 % and never pass a sequence number twice; the receiver's own counters must match the truth.
TEST(redundancy_relay_k2_like) {
    const Sim on = RunRelay(7, 28, 2, 20, 300.0, true);
    const Sim off = RunRelay(7, 28, 2, 20, 300.0, false);
    const double lossOn = 1.0 - (double)on.delivered / on.sent, lossOff = 1.0 - (double)off.delivered / off.sent;
    const double p1 = (double)on.firstLostTruth / on.sent;
    std::printf("  redundancy k2-like: first-copy loss %.2f %%, without %.2f %%, with %.3f %%, rec %llu dup %llu lost %llu\n",
                100 * p1, 100 * lossOff, 100 * lossOn, on.rx.rec, on.rx.dup, on.rx.lost);
    CHECK(p1 > 0.03 && p1 < 0.09);                 // the model is in K2's range
    CHECK(lossOff > 0.03);
    CHECK(lossOn < 0.01 && lossOn < lossOff / 4);
    CHECK(on.passedTwice == 0 && off.passedTwice == 0);
    CHECK(on.rx.first + on.rx.rec == on.delivered);
    // lost settles once a number leaves the window: all but the last kWindow sequence numbers
    const uint64_t undelivered = on.sent - on.delivered;
    CHECK(on.rx.lost <= undelivered && on.rx.lost + red::kWindow >= undelivered);
}

// Long outages (runs of ~40 packets, ~0.5 s) are not what a 40 ms copy fixes: both copies fall in the same outage.
// Negative control: the gain must be small here, so the K2-like gain is not an artifact of the simulator.
TEST(redundancy_long_outage_control) {
    const Sim on = RunRelay(11, 2, 40, 5, 300.0, true);
    const Sim off = RunRelay(11, 2, 40, 5, 300.0, false);
    const double lossOn = 1.0 - (double)on.delivered / on.sent, lossOff = 1.0 - (double)off.delivered / off.sent;
    std::printf("  redundancy long outages: without %.2f %%, with %.2f %%\n", 100 * lossOff, 100 * lossOn);
    CHECK(lossOff > 0.02);
    CHECK(lossOn > lossOff / 2);
}

TEST(redundancy_restart_resets_window) {
    red::Rx rx;
    for (uint32_t s = 0; s < 5000; ++s) CHECK(rx.Accept(s, false));
    CHECK(rx.Accept(0, false));          // the sender restarted: 0 again is passed on, not dropped as old
    CHECK(rx.resets == 1);
    CHECK(!rx.Accept(0, true));          // its copy is a duplicate
    CHECK(rx.Accept(1, false));
}

TEST(redundancy_reorder_and_old) {
    red::Rx rx;
    CHECK(rx.Accept(10, false));
    CHECK(rx.Accept(12, false));
    CHECK(rx.Accept(11, true));          // late, only its copy: passed on, counted rec
    CHECK(!rx.Accept(11, false));        // the first copy after it: duplicate
    CHECK(rx.rec == 1 && rx.dup == 1);
    CHECK(rx.Accept(10 + red::kWindow + 5, false));
    CHECK(!rx.Accept(12, true));         // now older than the window
    CHECK(rx.old == 1);
}

TEST(redundancy_queue_full_skips_copy) {
    red::Tx tx; uint8_t out[red::kMaxPacket]; const uint8_t d[8] = {};
    for (uint32_t i = 0; i < red::kPending + 3; ++i) tx.First(d, sizeof(d), 0.0, out);
    CHECK(tx.count == red::kPending && tx.skipped == 3);
    uint32_t n = 0; while (tx.Due(red::kCopyDelayMs)) ++n;
    CHECK(n == red::kPending && tx.copies == red::kPending);
    CHECK(tx.Due(1e9) == nullptr);
}

TEST(redundancy_budget_first_copies_win) {
    // 250 pkt/s of first copies against a 300 pkt/s budget: about 50 of the 250 copies a second fit.
    red::Budget b; b.ratePps = 300.0;
    uint64_t sent = 0;
    for (int i = 0; i < 2500; ++i) {                  // 10 s at 4 ms
        const double t = i * 4.0;
        b.SpendFirst(t);
        if (b.AllowCopy(t)) ++sent;
    }
    CHECK(sent > 400 && sent < 600);                  // ~50/s of 10 s
    CHECK(sent + b.over == 2500);
    red::Budget none;                                 // 0 = no budget: every copy goes
    for (int i = 0; i < 100; ++i) { none.SpendFirst(i); CHECK(none.AllowCopy(i)); }
    CHECK(none.over == 0);
}

TEST(redundancy_jam_watch) {
    // Healthy and loaded: 250 queued a second, the queue stays at ~5 -> never jammed.
    red::JamWatch ok; uint64_t added = 0;
    for (int s = 0; s < 20; ++s) { added += 250; CHECK(!ok.Sample(5, added, 0)); }
    // Jammed: the queue grows by all that is added -> jammed on the 4th sample (3 s of history).
    red::JamWatch j; added = 0; uint64_t q = 0; int hit = -1;
    for (int s = 0; s < 10 && hit < 0; ++s) { added += 250; q += 250; if (j.Sample(q, added, 0)) hit = s; }
    CHECK(hit == 3);
    // Jammed against a full (small) queue: sends refused, the queue does not move -> jammed.
    red::JamWatch f; uint64_t refused = 0; hit = -1;
    for (int s = 0; s < 10 && hit < 0; ++s) { refused += 250; if (f.Sample(270, 1000, refused)) hit = s; }
    CHECK(hit == 3);
    // Idle (nothing sent) with a few reliable packets left in the queue: not enough tries -> never jammed.
    red::JamWatch idle;
    for (int s = 0; s < 10; ++s) CHECK(!idle.Sample(2, 7, 0));
    // An empty queue in the span is never a jam.
    red::JamWatch e; added = 0;
    for (int s = 0; s < 10; ++s) { added += 250; CHECK(!e.Sample(s % 4 ? 300 : 0, added, 0)); }
}

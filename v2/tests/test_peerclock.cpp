#include "test.h"
#include "../net/peerclock.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace v2::net;

namespace {
// Simulated ping/pong at 10 Hz for `seconds`. The remote clock = local * (1 + ppm 1e-6) + offset0. One-way delays:
// base + a heavy-tailed jitter drawn independently each way. Returns p95 and max |estimate - truth| after warmUp s.
struct ClockRun { double p95Us, maxUs; uint64_t steps; bool monotonic; };
ClockRun RunClock(double seconds, int64_t offset0, double ppm, uint64_t baseUs, uint64_t jitterUs, unsigned seed,
                  double warmUp = 2.0, int64_t jumpAtS = -1, int64_t jumpUs = 0) {
    Rng rng(seed);
    PeerClock pc;
    std::vector<double> err;
    bool mono = true;
    double lastHost = -1e30;
    auto remote = [&](double local, double t) {
        const int64_t j = (jumpAtS >= 0 && t >= (double)jumpAtS) ? jumpUs : 0;
        return local * (1.0 + ppm * 1e-6) + (double)offset0 + (double)j;
    };
    struct Smp { uint64_t t0, t1, t2, t3; double t; };
    std::vector<Smp> smp;
    for (uint64_t local = 1000000; local < (uint64_t)(seconds * 1e6) + 1000000; local += 100000) {
        auto delay = [&] {
            const unsigned u = rng.Below(1000);   // 80 %: small jitter, 20 %: up to 10x (bursts)
            const uint64_t j = u < 800 ? rng.Below((unsigned)jitterUs + 1) : rng.Below((unsigned)(10 * jitterUs) + 1);
            return baseUs + j;
        };
        const double t = (local - 1000000) / 1e6;
        const uint64_t t0 = local;
        const uint64_t d1 = delay(), d2 = delay();
        const uint64_t t1 = (uint64_t)remote((double)(t0 + d1), t);
        const uint64_t t2 = t1 + 20;                       // the ponger's own processing
        smp.push_back({ t0, t1, t2, t0 + d1 + 20 + d2, t });
    }
    // The session reads pongs in arrival order (t3 = its clock when one arrives): with bursts longer than the 100 ms ping
    // spacing, pongs overtake each other, so feed them sorted by t3, as they would arrive.
    std::stable_sort(smp.begin(), smp.end(), [](const Smp& a, const Smp& b) { return a.t3 < b.t3; });
    for (const Smp& s : smp) {
        const uint64_t t3 = s.t3; const double t = s.t;
        pc.OnSample(s.t0, s.t1, s.t2, t3);
        if (pc.Synced() && t >= warmUp) {
            const double truth = remote((double)t3, t) - (double)t3;
            err.push_back(fabs((double)pc.OffsetUs() - truth));
            const double host = (double)t3 + (double)pc.OffsetUs();
            if (host < lastHost && !(jumpAtS >= 0 && fabs(t - (double)jumpAtS) < 5.0)) mono = false;
            lastHost = host;
        }
    }
    std::sort(err.begin(), err.end());
    const double p95 = err.empty() ? 1e30 : err[(size_t)(err.size() * 0.95)];
    return { p95, err.empty() ? 1e30 : err.back(), pc.Steps(), mono };
}
}  // namespace

TEST(peerclock_lan) {
    const ClockRun r = RunClock(600, 123456789, 0, 100, 300, 1);
    CHECK(r.p95Us <= 200 && r.monotonic);
    std::printf("  lan: p95 %.0f us, max %.0f us\n", r.p95Us, r.maxUs);
}

TEST(peerclock_internet_jitter) {
    // 15 ms each way + 0..5 ms jitter, 20 % bursts up to 50 ms: S-link's bar is p95 <= 2 ms.
    const ClockRun r = RunClock(600, -987654321, 0, 15000, 5000, 2);
    CHECK(r.p95Us <= 2000 && r.monotonic);
    std::printf("  internet: p95 %.0f us, max %.0f us\n", r.p95Us, r.maxUs);
}

TEST(peerclock_relay_jitter) {
    // Epic's relay as K1 run 2 measured it (docs/v2/design/eos-core.md): ~120 ms each way, 0..6 ms jitter each way, 20 %
    // bursts up to 60 ms. The 2 s min-rtt pick missed L4's 2 ms bar here; the detrended median must hold 1 ms.
    const ClockRun r = RunClock(600, 42000000, 0, 120000, 6000, 5);
    CHECK(r.p95Us <= 1000 && r.monotonic && r.steps == 0);
    std::printf("  relay: p95 %.0f us, max %.0f us, steps %llu, monotonic %d\n", r.p95Us, r.maxUs, (unsigned long long)r.steps, (int)r.monotonic);
}

TEST(peerclock_relay_drift) {
    // The same relay path between two PCs whose clocks drift 100 ppm apart: the slope keeps the median from lagging.
    const ClockRun r = RunClock(600, -5000000, 100, 120000, 6000, 6, 70.0);
    CHECK(r.p95Us <= 1000 && r.monotonic && r.steps == 0);
    std::printf("  relay + 100 ppm: p95 %.0f us, max %.0f us, steps %llu, monotonic %d\n", r.p95Us, r.maxUs, (unsigned long long)r.steps, (int)r.monotonic);
}

TEST(peerclock_drift) {
    // 50 ppm: the true offset moves 50 us/s; the 2 s windows follow it.
    const ClockRun r = RunClock(600, 5000000, 50, 2000, 1000, 3);
    CHECK(r.p95Us <= 2000 && r.monotonic && r.steps == 0);
    std::printf("  drift 50 ppm: p95 %.0f us, max %.0f us\n", r.p95Us, r.maxUs);
}

TEST(peerclock_step_on_jump) {
    // The remote clock jumps by 1 s at t = 100 s: one step, then back within the bar.
    const ClockRun r = RunClock(300, 0, 0, 2000, 1000, 4, 110.0, 100, 1000000);
    CHECK(r.steps == 1 && r.p95Us <= 2000);
    std::printf("  jump: p95 %.0f us, max %.0f us, steps %llu\n", r.p95Us, r.maxUs, (unsigned long long)r.steps);
}

TEST(peerclock_rejects) {
    PeerClock pc;
    pc.OnSample(1000, 5000, 4000, 900);         // t3 < t0
    pc.OnSample(1000, 5000, 9000, 2000);        // negative rtt
    pc.OnSample(0, 10, 10, 3000000);            // rtt 3 s
    CHECK(!pc.Synced() && pc.Samples() == 0);
    pc.OnSample(1000, 101500, 101500, 3000);    // rtt 2 ms, offset +99.5 ms
    CHECK(pc.Synced() && pc.OffsetUs() == 99500 && pc.RttUs() == 2000);
}

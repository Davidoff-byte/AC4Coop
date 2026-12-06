#include "test.h"
#include "../net/hostclock.h"

using namespace v2::net;

// Two-machine run 1's clocks (docs/v2/evidence/two-machine.md): the guest PC's local clock 232832.8 s ahead of the
// host's. The guest reads host time for minutes in the world, then joins (F8), then the clock syncs.
namespace {
constexpr uint64_t kS = 1000000;
constexpr uint64_t kHostUp = 161540ull * kS;                     // the host PC's clock when the guest starts
constexpr int64_t  kOffset = -232832800000ll;                     // host - guest
constexpr uint64_t kGuestUp = kHostUp - (uint64_t)kOffset;       // the guest PC's clock then

struct Run { uint64_t afterSync1, afterSync2; uint64_t truth1, truth2; };

// The guest starts at kGuestUp, reads host time every 1 s for 260 s unsynced, then syncs and reads for 150 s more.
Run Guest(bool joinerClock) {
    HostClock hc; hc.joinerClock = joinerClock;
    hc.Start(false, kGuestUp);
    hc.Publish(false, 0);
    uint64_t local = kGuestUp;
    for (int i = 0; i < 260; ++i) { local += kS; hc.Publish(false, 0); hc.Now(local); }
    hc.Publish(true, kOffset);
    local += kS;  const uint64_t a = hc.Now(local);
    local += 150 * kS; const uint64_t b = hc.Now(local);
    return { a, b, local - 150 * kS + (uint64_t)kOffset, local + (uint64_t)kOffset };
}
}  // namespace

TEST(hostclock_run1_freezes_without_joinerclock) {   // the negative control: the bug as run 1 showed it
    const Run r = Guest(false);
    CHECK(r.afterSync2 == r.afterSync1);           // stood still for 150 s
    CHECK(r.afterSync1 > r.truth1 + 200000ull * kS); // and sat 2.7 days ahead of the host's real time
}

TEST(hostclock_run1_runs_with_joinerclock) {
    const Run r = Guest(true);
    CHECK(r.afterSync1 == r.truth1);               // the first read after the sync is the host's time
    CHECK(r.afterSync2 - r.afterSync1 == 150 * kS);
    CHECK(r.afterSync2 == r.truth2);
}

TEST(hostclock_joiner_starts_low_and_steps_forward) {
    HostClock hc; hc.joinerClock = true;
    hc.Start(false, kGuestUp);
    hc.Publish(false, 0);
    const uint64_t pre = hc.Now(kGuestUp + 5 * kS);
    CHECK(pre == (uint64_t)HostClock::kJoinerStartUs + 5 * kS);
    hc.Publish(true, kOffset);
    const uint64_t post = hc.Now(kGuestUp + 6 * kS);
    CHECK(post == kHostUp + 6 * kS);
    CHECK(hc.steps.load() == 0);                    // a step forward is not counted
}

TEST(hostclock_rejoin_keeps_the_offset) {           // a link drop resets the session's clock: offset 0, not synced
    HostClock hc; hc.joinerClock = true;
    hc.Start(false, kGuestUp);
    hc.Publish(true, kOffset);
    const uint64_t a = hc.Now(kGuestUp + kS);
    hc.Publish(false, 0);                           // the rejoin, before its sync
    const uint64_t b = hc.Now(kGuestUp + 3 * kS);
    CHECK(b - a == 2 * kS);
    hc.Publish(true, kOffset + 300);                // the new sync, 300 us apart: held by the clamp, no step taken
    const uint64_t c = hc.Now(kGuestUp + 4 * kS);
    CHECK(c - b == kS + 300);
    CHECK(hc.steps.load() == 0);
}

TEST(hostclock_small_step_back_held_large_taken) {
    HostClock hc; hc.joinerClock = true;
    hc.Start(true, 0);                              // a host: offset 0
    const uint64_t a = hc.Now(100 * kS);
    hc.Publish(true, -500000);                      // 0.5 s back: estimator noise, held
    CHECK(hc.Now(100 * kS + 100000) == a);
    CHECK(hc.steps.load() == 0);
    hc.Publish(true, -5000000);                     // 5 s back: a new timeline, taken
    const uint64_t b = hc.Now(100 * kS + 200000);
    CHECK(b == 95 * kS + 200000);
    CHECK(hc.steps.load() == 1 && hc.lastStepUs.load() == (int64_t)(a - b));
    CHECK(hc.Now(100 * kS + 300000) == b + 100000);  // and runs on from there
}

TEST(hostclock_host_unchanged) {                    // joinerClock changes nothing on the host
    HostClock on, off; on.joinerClock = true;
    on.Start(true, 7 * kS); off.Start(true, 7 * kS);
    on.Publish(true, 0); off.Publish(true, 0);
    for (uint64_t l = 7 * kS; l < 9 * kS; l += 250000) CHECK(on.Now(l) == off.Now(l));
}

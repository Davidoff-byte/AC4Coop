#pragma once
// Host time on this copy: local clock + the session's PeerClock offset, never running back (v1 PeerClock clamp,
// peer_clock.cpp:139-150). Pure (no I/O, no config read); net.cpp owns one, v2/tests/test_hostclock.cpp tests it.
//
// [Net] JoinerClock (two-machine run 1, 2026-12-06): the guest PC's clock read 232833 s ahead of the host's. Before the
// sync a joiner used its own clock as host time (offset 0), and the clamp then held host time at that reading: it stood
// still for 2.7 days (the guest never built the host's body; its poses all bore one stamp). With joinerClock:
//   - a joiner's host time starts at 600 s at Start (below almost any host PC's uptime), so the first sync steps it
//     forward; 600 s, not 0, so "now - window" sums do not underflow before the sync;
//   - while not synced (before the first sync, and in a rejoin until its sync) the last synced offset stays;
//   - a step back over 1 s (a sync to a host PC up less than that) is taken, not held, and counted.
#include <atomic>
#include <cstdint>

namespace v2::net {

struct HostClock {
    static constexpr int64_t  kJoinerStartUs = 600000000;
    static constexpr uint64_t kStepBackUs = 1000000;

    bool                  joinerClock = false;
    std::atomic<int64_t>  offsetUs{0};
    std::atomic<uint64_t> lastUs{0};
    std::atomic<uint32_t> steps{0};       // steps back taken (joinerClock)
    std::atomic<int64_t>  lastStepUs{0};  // the size of the last one

    void Start(bool host, uint64_t localUs) {
        if (!host && joinerClock) offsetUs.store(kJoinerStartUs - (int64_t)localUs);
    }
    // The session's offset (0 while not synced). Returns true when it was stored.
    bool Publish(bool synced, int64_t sessionOffsetUs) {
        if (joinerClock && !synced) return false;
        offsetUs.store(sessionOffsetUs);
        return true;
    }
    uint64_t Now(uint64_t localUs) {
        const uint64_t t = localUs + (uint64_t)offsetUs.load();
        uint64_t last = lastUs.load();
        if (joinerClock && t + kStepBackUs < last && lastUs.compare_exchange_strong(last, t)) {
            lastStepUs.store((int64_t)(last - t)); steps.fetch_add(1);
            return t;
        }
        while (t > last && !lastUs.compare_exchange_weak(last, t)) {}
        return t > last ? t : last;
    }
};

}  // namespace v2::net

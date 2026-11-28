#pragma once
// PeerClock: the one host timeline (docs/v2/ARCHITECTURE.md R10, s7). NTP-style samples from CLOCK ping/pong
// (t0 ping sent, t1 ping received, t2 pong sent, t3 pong received): rtt = (t3 - t0) - (t2 - t1), offset =
// ((t1 - t0) + (t2 - t3)) / 2 = remote - local. The least-delayed sample bounds the error by rtt / 2, so the estimate is
// the min-rtt sample of the current and the previous 2 s window (it follows drift and route changes within 4 s). The
// published offset steps on the first sample and on a change > 50 ms; otherwise it slews at most 5 % of the elapsed
// local time, so the host time a consumer reads never runs backwards. Pure code, unit-tested in v2/tests.
#include <cstdint>

namespace v2::net {

class PeerClock {
public:
    static constexpr uint64_t kWindowUs = 2000000;
    static constexpr int64_t  kStepUs   = 50000;
    static constexpr uint64_t kMaxRttUs = 1000000;

    void     OnSample(uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3);
    bool     Synced() const { return synced_; }
    int64_t  OffsetUs() const { return offset_; }     // remote clock - local clock
    uint32_t RttUs() const { return rtt_; }           // the min rtt of the current and previous window
    uint64_t Samples() const { return samples_; }
    uint64_t Steps() const { return steps_; }

private:
    struct Best { bool have; uint32_t rtt; int64_t off; };
    Best     cur_ = {}, prev_ = {};
    uint64_t winStart_ = 0, lastUs_ = 0, samples_ = 0, steps_ = 0;
    int64_t  offset_ = 0;
    uint32_t rtt_ = 0;
    bool     synced_ = false;
};

}  // namespace v2::net

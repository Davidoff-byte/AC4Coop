#pragma once
// PeerClock: the one host timeline (docs/v2/ARCHITECTURE.md R10, s7). NTP-style samples from CLOCK ping/pong
// (t0 ping sent, t1 ping received, t2 pong sent, t3 pong received): rtt = (t3 - t0) - (t2 - t1), offset =
// ((t1 - t0) + (t2 - t3)) / 2 = remote - local.
//
// The estimate (docs/v2/design/eos-core.md, amendment 3): the median of the last 10 s of offsets, each moved to now along
// the drift slope, which is a least-squares fit of every sample of the last 60 s (0 with fewer than 20 samples or under
// 10 s of span; clamped to +-200 ppm). Until 2026-12-08 it was the min-rtt sample of the current and the previous 2 s
// window: exact on a LAN, but through Epic's relay (one-way jitter ~7 ms each way) its p95 error was 1552 us against the
// detrended median's 425 (K1 run 2's samples). Since 2026-12-09 the median is over the window's lowest-rtt quarter
// (kLowRttMin samples at least, else all): a one-way wait (a frame before a stamp) adds to both rtt and offset error, so
// the low-rtt samples carry the least of it (two copies on one PC: ~-3.6 ms for ~2 min with all samples). Unit-test p95,
// all samples -> lowest quarter: frame wait 4940 -> 1772 us, relay + frame wait 5474 -> 2929, relay 639 -> 644, relay +
// 100 ppm 534 -> 633, internet 540 -> 545, lan 29 -> 31 (the lowest tenth: 1067, 2438, 748, 598, 511, 31). The published offset steps on the first sample and on a change > 50 ms (and a
// step clears the history: a new regime); otherwise it slews at most 5 % of the elapsed local time, so the host time a
// consumer reads never runs backwards. RttUs stays the min rtt of the current and previous 2 s window (the reliable
// channel's RTO). Pure code, unit-tested in v2/tests.
#include <cstdint>

namespace v2::net {

class PeerClock {
public:
    static constexpr uint64_t kWindowUs   = 2000000;    // the rtt window
    static constexpr int64_t  kStepUs     = 50000;
    static constexpr uint64_t kMaxRttUs   = 1000000;
    static constexpr uint64_t kLevelUs    = 10000000;   // the median's span
    static constexpr uint64_t kSlopeUs    = 60000000;   // the slope fit's span
    static constexpr uint64_t kSlopeMinSpanUs = 10000000;
    static constexpr int      kSlopeMinSamples = 20;
    static constexpr double   kMaxSlope   = 2e-4;       // 200 ppm
    static constexpr int      kLowRttDiv  = 4;          // [Net] ClockLowRtt=1: the level uses the lowest-rtt 1 / kLowRttDiv
    static constexpr int      kLowRttMin  = 8;          // ... when that share holds this many samples, else all count
    static constexpr int      kHist       = 640;        // 64 s of the 10 Hz pings (kPingEveryUs); a full ring drops the oldest

    static void SetLowRtt(bool on) { s_lowRtt = on; }   // [Net] ClockLowRtt (default 0: every sample of the window)
    void     OnSample(uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3);
    bool     Synced() const { return synced_; }
    int64_t  OffsetUs() const { return offset_; }     // remote clock - local clock
    uint32_t RttUs() const { return rtt_; }           // the min rtt of the current and previous window
    uint64_t Samples() const { return samples_; }
    uint64_t Steps() const { return steps_; }
    double   SlopePpm() const { return slope_ * 1e6; }
    // Both modes' raw levels (before the slew) at the last sample, whichever mode is on: the other one is a shadow, so one run
    // compares them on the same samples (on one PC the true offset is 0). Low = all when the quarter holds < kLowRttMin.
    int64_t  LevelAllUs() const { return levelAll_; }
    int64_t  LevelLowUs() const { return levelLow_; }

private:
    struct Best { bool have; uint32_t rtt; int64_t off; };
    struct Smp  { uint64_t t; int64_t off; uint32_t rtt; };
    int64_t  Estimate(uint64_t now);
    int64_t  Level(uint64_t now, double b, uint32_t cut) const;   // the detrended upper median of the 10 s with rtt <= cut

    Best     cur_ = {}, prev_ = {};
    Smp      hist_[kHist] = {};
    int      head_ = 0, count_ = 0;                   // the ring: oldest at head_
    double   slope_ = 0;
    uint64_t winStart_ = 0, lastUs_ = 0, samples_ = 0, steps_ = 0;
    int64_t  offset_ = 0, levelAll_ = 0, levelLow_ = 0;
    uint32_t rtt_ = 0;
    bool     synced_ = false;
    inline static bool s_lowRtt = false;
};

}  // namespace v2::net

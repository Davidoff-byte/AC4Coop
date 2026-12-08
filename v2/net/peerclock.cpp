#include "peerclock.h"

#include <algorithm>

namespace v2::net {

int64_t PeerClock::Estimate(uint64_t now) {
    while (count_ && now - hist_[head_].t >= kSlopeUs) { head_ = (head_ + 1) % kHist; --count_; }
    // The drift slope: least squares over the 60 s, times relative to now (|dt| <= 6e7 us keeps the sums exact enough).
    double b = 0;
    const Smp& oldest = hist_[head_];
    if (count_ >= kSlopeMinSamples && now - oldest.t >= kSlopeMinSpanUs) {
        double mt = 0, mo = 0;
        for (int i = 0; i < count_; ++i) { const Smp& s = hist_[(head_ + i) % kHist]; mt += -(double)(now - s.t); mo += (double)s.off; }
        mt /= count_; mo /= count_;
        double sxx = 0, sxo = 0;
        for (int i = 0; i < count_; ++i) {
            const Smp& s = hist_[(head_ + i) % kHist];
            const double dt = -(double)(now - s.t) - mt;
            sxx += dt * dt; sxo += dt * ((double)s.off - mo);
        }
        if (sxx > 0) b = std::clamp(sxo / sxx, -kMaxSlope, kMaxSlope);
    }
    slope_ = b;
    // The level: the median of the last 10 s, each offset moved to now along the slope, over the samples whose rtt is in the
    // window's lowest 1 / kLowRttDiv (when that share holds kLowRttMin or more; else every sample of the window).
    static thread_local uint32_t r[kHist];
    int nr = 0;
    for (int i = 0; i < count_; ++i) {
        const Smp& s = hist_[(head_ + i) % kHist];
        if (now - s.t < kLevelUs) r[nr++] = s.rtt;
    }
    uint32_t cut = UINT32_MAX;
    if (nr / kLowRttDiv >= kLowRttMin) {
        std::nth_element(r, r + nr / kLowRttDiv, r + nr);
        cut = r[nr / kLowRttDiv];
    }
    // Both levels every time (the inactive one is the shadow the [Stats] clock line logs).
    levelAll_ = Level(now, b, UINT32_MAX);
    levelLow_ = cut == UINT32_MAX ? levelAll_ : Level(now, b, cut);
    return s_lowRtt ? levelLow_ : levelAll_;
}

int64_t PeerClock::Level(uint64_t now, double b, uint32_t cut) const {
    static thread_local int64_t v[kHist];
    int n = 0;
    for (int i = 0; i < count_; ++i) {
        const Smp& s = hist_[(head_ + i) % kHist];
        if (now - s.t < kLevelUs && s.rtt <= cut) v[n++] = s.off + (int64_t)(b * (double)(now - s.t));
    }
    // The upper median, never the mean of the two middle ones: across a clock jump those two sit on either side of it and
    // their mean is a level no sample has (which would step twice).
    std::nth_element(v, v + n / 2, v + n);
    return v[n / 2];
}

void PeerClock::OnSample(uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3) {
    const int64_t rtt = ((int64_t)t3 - (int64_t)t0) - ((int64_t)t2 - (int64_t)t1);
    if (t3 < t0 || rtt < 0 || (uint64_t)rtt > kMaxRttUs) return;   // a pong of another session, or a stall
    if (count_ && t3 < hist_[(head_ + count_ - 1) % kHist].t) return;   // out of order on the local clock: never
    const int64_t off = (((int64_t)t1 - (int64_t)t0) + ((int64_t)t2 - (int64_t)t3)) / 2;
    ++samples_;
    // rtt: the min of the current and the previous 2 s window (the reliable channel's RTO).
    if (!winStart_) winStart_ = t3;
    if (t3 - winStart_ >= kWindowUs) {
        // A window ended. If a whole window passed without a sample, the previous one is stale too.
        prev_ = (t3 - winStart_ < 2 * kWindowUs) ? cur_ : Best{};
        cur_ = Best{};
        winStart_ = t3;
    }
    if (!cur_.have || (uint32_t)rtt < cur_.rtt) cur_ = Best{ true, (uint32_t)rtt, off };
    rtt_ = (prev_.have && prev_.rtt < cur_.rtt) ? prev_.rtt : cur_.rtt;
    // offset: the detrended median of the history.
    if (count_ == kHist) { head_ = (head_ + 1) % kHist; --count_; }
    hist_[(head_ + count_) % kHist] = Smp{ t3, off, (uint32_t)rtt };
    ++count_;
    const int64_t est = Estimate(t3);
    const int64_t d = est - offset_;
    if (!synced_ || d > kStepUs || d < -kStepUs) {
        if (synced_) {
            ++steps_;
            // A new regime (the remote clock jumped): keep only the samples that agree with it.
            int keep = 0;
            for (int i = 0; i < count_; ++i) {
                const Smp s = hist_[(head_ + i) % kHist];
                const int64_t e = s.off - est;
                if (e <= kStepUs && e >= -kStepUs) hist_[(head_ + keep++) % kHist] = s;
            }
            if (!keep) hist_[head_] = hist_[(head_ + count_ - 1) % kHist], keep = 1;   // never empty: the newest stays
            count_ = keep;
        }
        offset_ = est; synced_ = true;
    } else {
        const int64_t maxSlew = (int64_t)((t3 - lastUs_) / 20);   // 5 % of the elapsed local time
        offset_ += d > maxSlew ? maxSlew : (d < -maxSlew ? -maxSlew : d);
    }
    lastUs_ = t3;
}

}  // namespace v2::net

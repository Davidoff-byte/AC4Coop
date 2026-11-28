#include "peerclock.h"

namespace v2::net {

void PeerClock::OnSample(uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3) {
    const int64_t rtt = ((int64_t)t3 - (int64_t)t0) - ((int64_t)t2 - (int64_t)t1);
    if (t3 < t0 || rtt < 0 || (uint64_t)rtt > kMaxRttUs) return;   // a pong of another session, or a stall
    const int64_t off = (((int64_t)t1 - (int64_t)t0) + ((int64_t)t2 - (int64_t)t3)) / 2;
    ++samples_;
    if (!winStart_) winStart_ = t3;
    if (t3 - winStart_ >= kWindowUs) {
        // A window ended. If a whole window passed without a sample, the previous one is stale too.
        prev_ = (t3 - winStart_ < 2 * kWindowUs) ? cur_ : Best{};
        cur_ = Best{};
        winStart_ = t3;
    }
    if (!cur_.have || (uint32_t)rtt < cur_.rtt) cur_ = Best{ true, (uint32_t)rtt, off };
    const Best& b = (prev_.have && prev_.rtt < cur_.rtt) ? prev_ : cur_;
    rtt_ = b.rtt;
    const int64_t d = b.off - offset_;
    if (!synced_ || d > kStepUs || d < -kStepUs) {
        if (synced_) ++steps_;
        offset_ = b.off; synced_ = true;
    } else {
        const int64_t maxSlew = (int64_t)((t3 - lastUs_) / 20);   // 5 % of the elapsed local time
        offset_ += d > maxSlew ? maxSlew : (d < -maxSlew ? -maxSlew : d);
    }
    lastUs_ = t3;
}

}  // namespace v2::net

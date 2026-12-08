#pragma once
// Relay redundancy (docs/v2/design/eos-core.md, "Relay redundancy (K3)"): on a relayed EOS link each game datagram goes
// twice, the copy kCopyDelayMs later, and the receiver passes on whichever copy arrives first. K2 measured the relay's
// loss as random and short (runs of 1-3 packets, ~25 ms) and independent of load, which is the loss a delayed second
// copy removes. Pure C++ (no EOS, no Windows): the bridge owns the sockets, v2/tests owns the checks.
//
// Wire (the bridge's redundant channel): 4 B little-endian header = seq (31 bits) | copy << 31, then the game datagram.
// So a datagram must be <= kMaxPayload; bigger ones go once on the plain data channel, as before.
#include <cstdint>
#include <cstring>

namespace red {

constexpr uint32_t kHeader = 4;
constexpr uint32_t kMaxPacket = 1170;                    // EOS_P2P_MAX_PACKET_SIZE (eos_p2p_types.h)
constexpr uint32_t kMaxPayload = kMaxPacket - kHeader;   // 1166
constexpr double   kCopyDelayMs = 40.0;                  // past K2's typical loss run (~25 ms)
constexpr uint32_t kWindow = 512;                        // receive window in sequence numbers (2 s at 250 Hz)
constexpr uint32_t kPending = 64;                        // queued second copies (250 Hz x 40 ms = 10)

// The handshake on the control channel: kHello on first contact (the receiver answers kAck); a peer that sent either
// sends redundantly to us, and we to it. kHello again from a known peer = it restarted: reset its receive window.
constexpr char kHello[] = "AC4B-RED1";
constexpr char kAck[] = "AC4B-RED1A";

inline void PutHeader(uint8_t* p, uint32_t seq, bool copy) {
    const uint32_t v = (seq & 0x7FFFFFFFu) | (copy ? 0x80000000u : 0u);
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
inline void GetHeader(const uint8_t* p, uint32_t* seq, bool* copy) {
    const uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    *seq = v & 0x7FFFFFFFu; *copy = (v & 0x80000000u) != 0;
}

// Sender side: numbers datagrams and holds each second copy until it is due.
struct Tx {
    struct Item { double dueMs; uint32_t len; uint8_t data[kMaxPacket]; };
    uint32_t seq = 0;
    Item q[kPending];
    uint32_t head = 0, count = 0;
    uint64_t copies = 0, skipped = 0;   // second copies sent; not queued because the queue was full

    // Builds the first copy into out (kHeader + n bytes) and queues the second. Returns the packet length.
    uint32_t First(const uint8_t* d, uint32_t n, double nowMs, uint8_t* out) {
        const uint32_t s = seq++;
        PutHeader(out, s, false); memcpy(out + kHeader, d, n);
        if (count == kPending) ++skipped;   // this one goes once (250 Hz x 40 ms needs 10 of the 64)
        else {
            Item& it = q[(head + count) % kPending]; ++count;
            it.dueMs = nowMs + kCopyDelayMs; it.len = kHeader + n;
            PutHeader(it.data, s, true); memcpy(it.data + kHeader, d, n);
        }
        return kHeader + n;
    }
    // The next due second copy, or nullptr. Call until nullptr each loop.
    const Item* Due(double nowMs) {
        if (!count || q[head].dueMs > nowMs) return nullptr;
        const Item* it = &q[head]; head = (head + 1) % kPending; --count; ++copies;
        return it;
    }
    void Reset() { seq = 0; head = count = 0; }
};

// Receiver side: passes each sequence number once and counts how the copies fared.
struct Rx {
    bool any = false;
    uint32_t base = 0;                 // the first sequence number seen (earlier ones are not counted as lost)
    uint32_t hi = 0;                   // highest sequence number seen
    uint64_t bits[kWindow / 64] = {};  // bit (s % kWindow) = s was passed on, for s in (hi - kWindow, hi]
    uint64_t first = 0, rec = 0, dup = 0, lost = 0, old = 0, resets = 0;
    // first: passed on as the first copy; rec: passed on as the second copy (the first was lost or very late);
    // dup: a copy of something already passed on; lost: left the window never seen (both copies lost);
    // old: older than the window; resets: the sender restarted (a big step back) or kHello again.

    bool Get(uint32_t s) const { return (bits[(s % kWindow) / 64] >> (s % 64)) & 1; }
    void Set(uint32_t s, bool v) {
        uint64_t& w = bits[(s % kWindow) / 64]; const uint64_t m = 1ull << (s % 64);
        w = v ? (w | m) : (w & ~m);
    }
    void Reset() { any = false; hi = 0; memset(bits, 0, sizeof(bits)); ++resets; }

    // true = pass this datagram on.
    bool Accept(uint32_t s, bool copy) {
        if (any && s + 4 * kWindow < hi) Reset();   // a restarted sender counts from 0 again
        if (!any) { any = true; base = hi = s; memset(bits, 0, sizeof(bits)); Set(s, true); (copy ? rec : first)++; return true; }
        if (s > hi) {
            const uint32_t step = s - hi;
            if (step >= kWindow) {                       // everything in the window leaves it
                for (uint32_t k = 0; k < kWindow && k <= hi; ++k) if (hi - k >= base && !Get(hi - k)) ++lost;
                lost += step - kWindow;                  // numbers that never entered the window: hi+1 .. s-kWindow
                memset(bits, 0, sizeof(bits));
            } else {
                for (uint32_t k = 1; k <= step; ++k) {   // the numbers that drop out at the bottom
                    if (hi + k >= kWindow) { const uint32_t out = hi + k - kWindow; if (out >= base && !Get(out)) ++lost; }
                    Set(hi + k, false);
                }
            }
            hi = s; Set(s, true); (copy ? rec : first)++; return true;
        }
        if (hi - s >= kWindow) { ++old; return false; }
        if (Get(s)) { ++dup; return false; }
        Set(s, true); (copy ? rec : first)++; return true;
    }
};

// Send budget per peer (eos-core.md K4): a relayed connection jams past some packet rate, so second copies are sent
// only while the peer's packets stay under ratePps. First copies always go and use up the budget first. Token bucket,
// burst = 100 ms of the rate.
struct Budget {
    double ratePps = 0;    // 0 = no budget
    double tokens = 0, lastMs = -1;
    uint64_t over = 0;     // second copies not sent because the budget was spent
    void Refill(double nowMs) {
        const double cap = ratePps * 0.1;
        if (lastMs < 0) { tokens = cap; lastMs = nowMs; return; }
        tokens += (nowMs - lastMs) * ratePps / 1000.0; lastMs = nowMs;
        if (tokens > cap) tokens = cap;
    }
    void SpendFirst(double nowMs) { if (ratePps <= 0) return; Refill(nowMs); tokens = tokens >= 1 ? tokens - 1 : 0; }
    bool AllowCopy(double nowMs) {
        if (ratePps <= 0) return true;
        Refill(nowMs);
        if (tokens < 1) { ++over; return false; }
        tokens -= 1; return true;
    }
};

// Jam watchdog (eos-core.md K4): EOS gives no notice when a relayed connection's outgoing queue stops draining. One
// sample a second of (queued packets, packets handed to EOS so far, sends refused so far); over the last kSpan samples
// the queue is jammed when it held packets throughout, we tried to send >= kMinTries, and fewer than 1 in 20 of
// what was queued left it. Counts are for the whole P2P interface (EOS_P2P_GetPacketQueueInfo has no per-peer form).
struct JamWatch {
    static constexpr int kSpan = 4;            // 4 samples 1 s apart = 3 s
    static constexpr uint64_t kMinTries = 30;
    struct S { uint64_t q, added, refused; };
    S s[kSpan] = {};
    int n = 0;
    uint64_t lastDrained = 0, lastTries = 0;   // of the last full span, for the log line
    void Clear() { n = 0; }
    // true = jammed over the last 3 s (the caller resets the connection and calls Clear).
    bool Sample(uint64_t q, uint64_t added, uint64_t refused) {
        if (n == kSpan) { for (int k = 1; k < kSpan; ++k) s[k - 1] = s[k]; --n; }
        s[n++] = { q, added, refused };
        if (n < kSpan) return false;
        const S& a = s[0]; const S& b = s[kSpan - 1];
        for (int k = 0; k < kSpan; ++k) if (!s[k].q) return false;
        const uint64_t added3 = b.added - a.added, tries = added3 + (b.refused - a.refused);
        const uint64_t drained = a.q + added3 > b.q ? a.q + added3 - b.q : 0;
        lastDrained = drained; lastTries = tries;
        return tries >= kMinTries && drained * 20 < added3 + a.q;
    }
};

}  // namespace red

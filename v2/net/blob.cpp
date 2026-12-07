// net/blob (blob.h): host -> peers byte strings on the reliable event channel, streamed and assembled on the net thread.
#include "blob.h"
#include "wire.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstring>
#include <memory>

namespace v2::net::blob {
namespace {

using Bytes = std::shared_ptr<const std::vector<uint8_t>>;

SRWLOCK g_lock = SRWLOCK_INIT;   // guards g_offer and g_done (any thread); the stream / assembly state is net thread only

struct Offered { uint32_t version = 0, crc = 0, tag = 0; Bytes bytes; };
Offered g_offer[kChannels];

struct Done { Got got; Bytes bytes; };
Done g_done[kChannels];
volatile LONG g_receiving[kChannels] = {};

// net thread only
struct Stream { uint32_t version = 0, crc = 0, tag = 0, off = 0; int stage = 0; Bytes bytes; };   // 0 idle, 1 begin, 2 chunks, 3 end, 4 done
Stream g_stream[kMaxPeers][kChannels];
struct Asm { bool active = false; uint32_t version = 0, size = 0, crc = 0, tag = 0, got = 0; std::vector<uint8_t> buf; };
Asm    g_asm[kChannels];
Stats  g_stats = {};

struct CrcTable { uint32_t t[256]; CrcTable() { for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; } } };
const CrcTable& Table() { static const CrcTable k; return k; }   // thread-safe init (any thread calls Crc32)

struct Shared { Shared() { AcquireSRWLockShared(&g_lock); } ~Shared() { ReleaseSRWLockShared(&g_lock); } };
struct Excl   { Excl() { AcquireSRWLockExclusive(&g_lock); } ~Excl() { ReleaseSRWLockExclusive(&g_lock); } };

}  // namespace

uint32_t Crc32(const uint8_t* p, size_t n) {
    const uint32_t* t = Table().t;
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) c = t[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

uint32_t Offer(uint8_t chan, const uint8_t* p, uint32_t n, uint32_t tag) {
    if (chan >= kChannels || !p || !n || n > kMaxBytes) return 0;
    const uint32_t crc = Crc32(p, n);
    Bytes b = std::make_shared<const std::vector<uint8_t>>(p, p + n);
    Excl lk;
    Offered& o = g_offer[chan];
    if (o.bytes && o.crc == crc && o.bytes->size() == n && o.tag == tag) return o.version;
    o.version += 1; o.crc = crc; o.tag = tag; o.bytes = std::move(b);
    ++g_stats.offers;
    return o.version;
}

bool Latest(uint8_t chan, Got& g) {
    if (chan >= kChannels) return false;
    Shared lk;
    if (!g_done[chan].bytes) return false;
    g = g_done[chan].got;
    return true;
}

bool CopyLatest(uint8_t chan, std::vector<uint8_t>& out, Got& g) {
    if (chan >= kChannels) return false;
    Bytes b;
    { Shared lk; if (!g_done[chan].bytes) return false; g = g_done[chan].got; b = g_done[chan].bytes; }
    out.assign(b->begin(), b->end());
    return true;
}

bool Receiving(uint8_t chan) { return chan < kChannels && g_receiving[chan] != 0; }

void Pump(PostFn post, uint32_t liveMask, uint8_t self) {
    Offered snap[kChannels];
    { Shared lk; for (int c = 0; c < kChannels; ++c) snap[c] = g_offer[c]; }
    for (uint8_t p = 0; p < kMaxPeers; ++p) {
        if (p == self || !(liveMask & (1u << p))) continue;
        for (uint8_t c = 0; c < kChannels; ++c) {
            if (!snap[c].bytes) continue;
            Stream& s = g_stream[p][c];
            if (s.version != snap[c].version) { s = Stream{}; s.version = snap[c].version; s.crc = snap[c].crc; s.tag = snap[c].tag; s.bytes = snap[c].bytes; s.stage = 1; }
            bool full = false;
            while (!full && s.stage >= 1 && s.stage <= 3) {
                Event e;
                Writer w(e.data, sizeof(e.data));
                const uint32_t size = (uint32_t)s.bytes->size();
                uint32_t n = 0;
                if (s.stage == 1) { e.type = kBegin; e.netId = s.version; w.U8(c); w.U32(size); w.U32(s.crc); w.U32(s.tag); }
                else if (s.stage == 2) {
                    n = size - s.off; if (n > kChunkData) n = kChunkData;
                    e.type = kChunk; e.netId = s.off; w.U8(c); w.U32(s.version); w.Bytes(s.bytes->data() + s.off, n);
                } else { e.type = kEnd; e.netId = s.version; w.U8(c); }
                e.len = (uint8_t)w.size();
                if (!post(p, e)) { full = true; break; }
                if (s.stage == 1) { ++g_stats.sentBegins; s.stage = size ? 2 : 3; }
                else if (s.stage == 2) { ++g_stats.sentChunks; s.off += n; if (s.off >= size) s.stage = 3; }
                else { ++g_stats.sentEnds; s.stage = 4; s.bytes.reset(); }
            }
        }
    }
}

In OnEvent(uint8_t peer, const Event& e, uint8_t* chanOut) {
    if (e.type != kBegin && e.type != kChunk && e.type != kEnd) return In::kNotBlob;
    Reader r(e.data, e.len);
    const uint8_t c = r.U8();
    if (chanOut) *chanOut = c;
    if (peer != 0 || c >= kChannels || !r.ok()) { ++g_stats.recvBad; return In::kBad; }
    Asm& a = g_asm[c];
    if (e.type == kBegin) {
        const uint32_t size = r.U32(), crc = r.U32(), tag = r.U32();
        if (!r.ok() || size > kMaxBytes) { ++g_stats.recvBad; a.active = false; InterlockedExchange(&g_receiving[c], 0); return In::kBad; }
        a.active = true; a.version = e.netId; a.size = size; a.crc = crc; a.tag = tag; a.got = 0;
        a.buf.assign(size, 0);
        InterlockedExchange(&g_receiving[c], 1);
        ++g_stats.recvBegins;
        return In::kTaken;
    }
    if (e.type == kChunk) {
        const uint32_t ver = r.U32();
        const size_t n = r.left();
        if (!r.ok() || !a.active || ver != a.version || e.netId != a.got || n > a.size - a.got) { ++g_stats.recvBad; return In::kBad; }
        r.Bytes(a.buf.data() + a.got, n);
        a.got += (uint32_t)n;
        ++g_stats.recvChunks;
        return In::kTaken;
    }
    // end
    InterlockedExchange(&g_receiving[c], 0);
    if (!a.active || e.netId != a.version || a.got != a.size || Crc32(a.buf.data(), a.buf.size()) != a.crc) {
        a.active = false; ++g_stats.recvBad; return In::kBad;
    }
    a.active = false;
    Bytes b = std::make_shared<const std::vector<uint8_t>>(std::move(a.buf));
    a.buf = std::vector<uint8_t>();
    {
        Excl lk;
        Done& d = g_done[c];
        d.got.version = a.version; d.got.size = a.size; d.got.crc = a.crc; d.got.tag = a.tag; d.got.from = peer; d.bytes = std::move(b);
    }
    ++g_stats.recvComplete;
    return In::kComplete;
}

void OnPeer(uint8_t peer, bool) {
    if (peer >= kMaxPeers) return;
    for (int c = 0; c < kChannels; ++c) g_stream[peer][c] = Stream{};
    if (peer == 0) for (int c = 0; c < kChannels; ++c) { g_asm[c].active = false; InterlockedExchange(&g_receiving[c], 0); }
}

Stats GetStats() { return g_stats; }

void ResetForTest() {
    Excl lk;
    for (int c = 0; c < kChannels; ++c) { g_offer[c] = Offered{}; g_done[c] = Done{}; g_asm[c] = Asm{}; g_receiving[c] = 0; }
    for (auto& row : g_stream) for (auto& s : row) s = Stream{};
    g_stats = {};
}

}  // namespace v2::net::blob

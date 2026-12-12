// sync/puppetlook (puppetlook.h).
#include "puppetlook.h"
#include "kinds.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/shiplook.h"
#include "../net/net.h"

#include <cstring>

namespace v2::puppetlook {
namespace {

constexpr uint64_t kReadUs = 1000000, kSendUs = 1000000, kStatsUs = 10000000;
constexpr uint8_t  kFmt = 1;
constexpr int      kMaxKeys = 52;
constexpr int      kHead = 1 + 4 + 8 + 1;   // fmt | ver | builder id | n

struct Peer { bool have = false; uint32_t ver = 0, hash = 0; uint64_t builder = 0; int n = 0; uint32_t keys[kMaxKeys] = {}; };
Peer g_p[net::kMaxPeers];
engine::puppet::Look g_own; uint32_t g_ownHash = 0, g_ownVer = 0, g_sentHash = 0;
uint64_t g_lastReadUs = 0, g_lastSendUs = 0, g_lastStatsUs = 0;
uint32_t s_tx = 0, s_rx = 0, s_builds = 0, s_keys = 0, s_builders = 0, s_missed = 0, s_asks = 0;

uint32_t HashLook(const uint32_t* keys, int n, uint64_t builder) {
    uint32_t h = engine::shiplook::Hash(keys, n);
    for (int b = 0; b < 8; ++b) { h ^= (uint32_t)(builder >> (8 * b)) & 0xFFu; h *= 0x01000193u; }
    return h ? h : 1u;
}

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kPuppetLook || r.rec.len < kHead || r.peer >= net::kMaxPeers) return;
    net::Reader rd(r.rec.data, r.rec.len);
    if (rd.U8() != kFmt) return;
    const uint32_t ver = rd.U32();
    const uint64_t builder = rd.U64();
    const int n = rd.U8();
    if (n > kMaxKeys || r.rec.len != kHead + 4 * n) return;
    uint32_t keys[kMaxKeys];
    for (int i = 0; i < n; ++i) keys[i] = rd.U32();
    if (!rd.ok()) return;
    ++s_rx;
    Peer& p = g_p[r.peer];
    const uint32_t h = HashLook(keys, n, builder);
    if (p.have && h == p.hash) { p.ver = ver; return; }
    p.have = true; p.ver = ver; p.builder = builder; p.n = n; p.hash = h; memcpy(p.keys, keys, 4u * (size_t)n);
    LOGI("[PLook] partner %u ver %u n %d builder %016llX hash %08X (ours: n %d builder %016llX) host %llu us\n", r.peer, ver, n,
         (unsigned long long)builder, h, g_own.n, (unsigned long long)g_own.builderId, (unsigned long long)net::HostNowUs());
}

void Send(uint64_t nowUs) {
    if (g_own.n < 0 || net::LivePeers() <= 0) return;
    if (g_ownHash == g_sentHash && nowUs - g_lastSendUs < kSendUs) return;
    g_sentHash = g_ownHash; g_lastSendUs = nowUs;
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const size_t off = net::BeginState(w, net::HostNowUs());
    net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x700029u);
    net::Writer rw(r.data, sizeof(r.data));
    rw.U8(kFmt); rw.U32(g_ownVer); rw.U64(g_own.builderId); rw.U8((uint8_t)g_own.n);
    for (int i = 0; i < g_own.n; ++i) rw.U32(g_own.keys[i]);
    r.kind = wire::kPuppetLook; r.mask = 0; r.len = (uint8_t)rw.size();
    net::AddRecord(w, r);
    net::EndCount(w, off, 1);
    if (net::SendState(body, w.size())) ++s_tx;
}

void Tick(void*, uint64_t nowUs) {
    if (nowUs - g_lastReadUs >= kReadUs) {
        g_lastReadUs = nowUs;
        engine::puppet::Look o;
        if (engine::puppet::OwnLook(&o) >= 0 && o.n <= kMaxKeys) {
            const uint32_t h = HashLook(o.keys, o.n, o.builderId);
            if (h != g_ownHash) {
                ++g_ownVer;
                LOGI("[PLook] self ver %u n %d builder %016llX hash %08X host %llu us\n", g_ownVer, o.n, (unsigned long long)o.builderId, h,
                     (unsigned long long)net::HostNowUs());
            }
            g_own = o; g_ownHash = h;
        } else g_own.n = -1;
    }
    Send(nowUs);
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        LOGI("[Stats] puppetlook mode=%d self n=%d hash=%08X tx=%u rx=%u builds=%u keys=%u builders=%u missed=%u asks=%u\n", Cfg().puppetLook,
             g_own.n, g_ownHash, s_tx, s_rx, s_builds, s_keys, s_builders, s_missed, s_asks);
    }
}

}  // namespace

bool Get(uint8_t peer, engine::puppet::Look* out) {
    if (!Cfg().puppetLook || peer >= net::kMaxPeers || !g_p[peer].have) return false;
    const Peer& p = g_p[peer];
    out->n = p.n; memcpy(out->keys, p.keys, 4u * (size_t)p.n); out->builderId = p.builder; out->mode = Cfg().puppetLook;
    return true;
}

uint32_t HashOf(uint8_t peer) { return Cfg().puppetLook && peer < net::kMaxPeers && g_p[peer].have ? g_p[peer].hash : 0u; }

void NoteBuilt(uint8_t peer, const engine::puppet::LookUsed& u) {
    ++s_builds; if (u.keys) ++s_keys; if (u.builder) ++s_builders; if (u.missed) ++s_missed; if (u.loadAsked) ++s_asks;
    LOGI("[PLook] body for peer %u: keys %d (missed %d) builder %d load asked %d hash %08X host %llu us\n", peer, u.keys ? 1 : 0, u.missed,
         u.builder ? 1 : 0, u.loadAsked ? 1 : 0, HashOf(peer), (unsigned long long)net::HostNowUs());
}

void Init() {
    if (!Cfg().puppetLook) return;
    net::OnRecordKind(wire::kPuppetLook, &OnRec);
    tick::Register("puppetlook", 296, &Tick);   // before avatar (300): this tick's partner record
    LOGI("[PLook] on, mode %d (each copy sends its body's builder id and selector keys; the partner's body is built with them)\n", Cfg().puppetLook);
}

}  // namespace v2::puppetlook

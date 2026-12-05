// sync/notoriety (notoriety.h; docs/v2/design/shared-notoriety.md).
#include "notoriety.h"
#include "kinds.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/notoriety.h"
#include "../net/net.h"

namespace v2::notoriety {
namespace {

namespace en = engine::notoriety;

constexpr int      kKinds = 2;                       // en::kLand, en::kNaval
constexpr uint64_t kTickUs = 100000, kSendUs = 500000, kStatsUs = 5000000, kStormWindowUs = 5000000;
constexpr uint32_t kStormMax = 10;                   // local changes per kind per 5 s before its sends stop for the window
constexpr uint8_t  kFormat = 1;
constexpr uint8_t  kRecLen = 1 + kKinds * (4 + 4 + 4 + 1);   // format u8 | per kind: ver u32 | level i32 | points i32 | flags u8
constexpr uint8_t  kFlagHave = 1, kFlagFree = 2;
const char* const  kName[kKinds] = { "land", "naval" };

struct Val { uint32_t ver = 0; int32_t level = 0, points = 0; };
// a newer than b: the version, then the more wanted (level, then points); every copy orders the same way, so they settle
bool Newer(const Val& a, const Val& b) {
    if (a.ver != b.ver) return a.ver > b.ver;
    if (a.level != b.level) return a.level > b.level;
    return a.points > b.points;
}

struct Kind {
    bool     have = false;       // a shared value exists (our first free read, or a peer's)
    bool     free = false;       // the engine's validator accepted this kind at the last tick
    bool     seenOk = false;
    int32_t  seenL = 0, seenP = 0;   // the engine's values after our last read / apply: anything else is a local change
    Val      v;                  // the shared value
    bool     pending = false;    // v must be applied when free
    uint64_t stormUs = 0; uint32_t stormN = 0; bool muted = false;
};
struct Peer { bool have = false; uint64_t rxUs = 0; Val v[kKinds]; uint8_t flags[kKinds] = {}; };

Kind     g_k[kKinds];
Peer     g_peer[net::kMaxPeers];
uint32_t g_logic = 0;
uint64_t g_lastTickUs = 0, g_lastSendUs = 0, g_lastStatsUs = 0;
bool     g_dirty = false;
uint32_t s_tx = 0, s_rx = 0, s_bad = 0, s_local[kKinds] = {}, s_apply[kKinds] = {}, s_fail[kKinds] = {}, s_pause[kKinds] = {};

unsigned long long HostUs() { return (unsigned long long)net::HostNowUs(); }

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kNotoriety) return;
    if (r.rec.len != kRecLen || r.peer >= net::kMaxPeers || r.peer == net::SelfId()) { ++s_bad; return; }
    net::Reader rd(r.rec.data, r.rec.len);
    if (rd.U8() != kFormat) { ++s_bad; return; }
    Peer p;
    for (int k = 0; k < kKinds; ++k) {
        p.v[k].ver = rd.U32(); p.v[k].level = (int32_t)rd.U32(); p.v[k].points = (int32_t)rd.U32(); p.flags[k] = rd.U8();
    }
    if (!rd.ok()) { ++s_bad; return; }
    p.have = true; p.rxUs = r.stampUs;
    g_peer[r.peer] = p; ++s_rx;
}

void Send() {
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const size_t off = net::BeginState(w, net::HostNowUs());
    net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x700012u);
    net::Writer rw(r.data, sizeof(r.data));
    rw.U8(kFormat);
    for (int k = 0; k < kKinds; ++k) {
        const Kind& K = g_k[k];
        rw.U32(K.v.ver); rw.U32((uint32_t)K.v.level); rw.U32((uint32_t)K.v.points);
        rw.U8((uint8_t)((K.have ? kFlagHave : 0) | (K.free ? kFlagFree : 0)));
    }
    r.kind = wire::kNotoriety; r.mask = 0; r.len = (uint8_t)rw.size();
    net::AddRecord(w, r);
    net::EndCount(w, off, 1);
    if (net::SendState(body, w.size())) ++s_tx;
}

void TickKind(int k, uint32_t logic, uint64_t nowUs) {
    Kind& K = g_k[k];
    int L = 0, P = 0;
    const bool rd = logic && en::Read(k, &L, &P);
    const bool fr = rd && en::Free(k);
    if (!fr) {
        if (K.free) { ++s_pause[k]; LOGI("[Notoriety] pause %s: the engine refuses %s changes now (read %d, level %d points %d) host %llu us\n", kName[k], kName[k], rd ? 1 : 0, L, P, HostUs()); }
        K.free = false;
    } else if (!K.free) {
        // first free read, a resume (lock / scope / ship context over) or a new NotorietyLogic: take the shared value
        K.free = true;
        if (!K.have) { K.have = true; K.v = Val{ 0, L, P }; g_dirty = true; }
        else if (L != K.v.level || P != K.v.points) K.pending = true;
        K.seenOk = true; K.seenL = L; K.seenP = P;
        LOGI("[Notoriety] resume %s: level %d points %d, shared ver %u level %d points %d host %llu us\n", kName[k], L, P, K.v.ver, K.v.level, K.v.points, HostUs());
    } else if (K.seenOk && (L != K.seenL || P != K.seenP)) {
        // a change this copy's engine made (a crime, a poster, a bribe, the DevTools pilot): the pair's newest value
        uint32_t top = K.v.ver;
        for (int p = 0; p < net::kMaxPeers; ++p) if (g_peer[p].have && g_peer[p].v[k].ver > top) top = g_peer[p].v[k].ver;
        if (nowUs - K.stormUs >= kStormWindowUs) { K.stormUs = nowUs; K.stormN = 0; if (K.muted) LOGI("[Notoriety] %s sends again\n", kName[k]); K.muted = false; }
        if (++K.stormN > kStormMax && !K.muted) { K.muted = true; LOGW("[Notoriety] %s: %u local changes in 5 s, sends held for the window\n", kName[k], K.stormN); }
        LOGI("[Notoriety] local %s: level %d points %d (was %d %d) ver %u host %llu us\n", kName[k], L, P, K.seenL, K.seenP, top + 1, HostUs());
        K.v = Val{ top + 1, L, P }; K.seenL = L; K.seenP = P; K.pending = false; ++s_local[k];
        if (!K.muted) g_dirty = true;
    }
    // the newest value among the peers'
    int from = -1;
    for (int p = 0; p < net::kMaxPeers; ++p) {
        const Peer& pp = g_peer[p];
        if (!pp.have || !(pp.flags[k] & kFlagHave) || !net::PeerLive((uint8_t)p)) continue;
        if (Newer(pp.v[k], K.v)) { K.v = pp.v[k]; K.have = true; K.pending = true; from = p; }
    }
    if (from >= 0 && !K.free)
        LOGI("[Notoriety] held %s: ver %u level %d points %d from peer %d (refused here now) host %llu us\n", kName[k], K.v.ver, K.v.level, K.v.points, from, HostUs());
    if (K.free && K.pending) {
        K.pending = false;
        if (L != K.v.level || P != K.v.points) {
            const bool ok = en::Apply(k, K.v.level, K.v.points);
            int L2 = -1, P2 = 0;
            en::Read(k, &L2, &P2);
            K.seenOk = true; K.seenL = L2; K.seenP = P2;
            if (ok) ++s_apply[k]; else ++s_fail[k];
            LOGI("[Notoriety] apply %s: ver %u level %d points %d (was %d %d) -> read %d %d ok %d host %llu us\n", kName[k], K.v.ver, K.v.level,
                 K.v.points, L, P, L2, P2, ok ? 1 : 0, HostUs());
        }
    }
}

void Tick(void*, uint64_t nowUs) {
    if (nowUs - g_lastTickUs < kTickUs) return;
    g_lastTickUs = nowUs;
    const uint32_t logic = en::Logic();
    if (logic != g_logic) {
        LOGI("[Notoriety] NotorietyLogic %08X -> %08X (a reload counts as a resume) host %llu us\n", g_logic, logic, HostUs());
        g_logic = logic;
        for (Kind& K : g_k) { K.free = false; K.seenOk = false; }
    }
    for (int k = 0; k < kKinds; ++k) TickKind(k, logic, nowUs);
    if ((g_k[0].have || g_k[1].have) && net::LivePeers() > 0 && (g_dirty || nowUs - g_lastSendUs >= kSendUs)) {
        g_dirty = false; g_lastSendUs = nowUs;
        Send();
    }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        int l[kKinds] = { -1, -1 }, p[kKinds] = {};
        for (int k = 0; k < kKinds; ++k) if (logic) en::Read(k, &l[k], &p[k]);
        LOGI("[Stats] notoriety self land=%d/%d free=%d naval=%d/%d free=%d | shared land ver=%u %d/%d naval ver=%u %d/%d | tx=%u rx=%u bad=%u "
             "local=%u/%u apply=%u/%u fail=%u/%u pause=%u/%u host %llu us\n", l[0], p[0], g_k[0].free ? 1 : 0, l[1], p[1], g_k[1].free ? 1 : 0,
             g_k[0].v.ver, g_k[0].v.level, g_k[0].v.points, g_k[1].v.ver, g_k[1].v.level, g_k[1].v.points, s_tx, s_rx, s_bad, s_local[0],
             s_local[1], s_apply[0], s_apply[1], s_fail[0], s_fail[1], s_pause[0], s_pause[1], HostUs());
    }
}

}  // namespace

void Init() {
    if (!Cfg().sharedNotoriety) return;
    net::OnRecordKind(wire::kNotoriety, &OnRec);
    tick::Register("notoriety", 265, &Tick);
    LOGI("[Notoriety] on (one wanted level per kind for the pair: newest change wins, ties to the more wanted)\n");
}

}  // namespace v2::notoriety

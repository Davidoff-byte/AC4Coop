// sync/shiplook (shiplook.h).
#include "shiplook.h"
#include "kinds.h"
#include "peership.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/shiplook.h"
#include "../engine/spawnlib.h"
#include "../net/net.h"

#include <cstdio>
#include <cstring>

namespace v2::shiplook {
namespace {

namespace look = engine::shiplook;
constexpr uint64_t kReadUs = 1000000, kSendUs = 1000000, kStatsUs = 5000000, kRebuildGapUs = 20000000;
constexpr uint8_t  kFmt = 1;
constexpr uint32_t kTagBase = 0x7A100000u;   // sync/peership TagOf(peer)
constexpr int      kHead = 1 + 4 + 8 + 1;    // fmt | ver | tpl | n

struct Peer {
    bool have = false; uint32_t ver = 0, hash = 0; uint64_t tpl = 0; int n = 0; uint32_t keys[look::kMaxKeys] = {};
    uint32_t tried = 0;          // the hash the last Jackdaw build for this peer was given (0: none: no record, look off, refused)
    uint64_t rebuildUs = 0, devRebuildUs = 0, firstGhostUs = 0;
};
Peer g_p[net::kMaxPeers];

look::Own g_own; uint32_t g_ownHash = 0, g_ownVer = 0, g_sentHash = 0; int g_ownBadLogged = -1;
uint64_t g_lastReadUs = 0, g_lastSendUs = 0, g_lastStatsUs = 0;
uint32_t g_rbSeq = 0;
uint32_t s_tx = 0, s_rx = 0, s_bad = 0, s_applied = 0, s_refused = 0, s_rebuilds = 0, s_rb = 0, s_rbMatch = 0, s_rbOwn = 0;

unsigned long long HostUs() { return (unsigned long long)net::HostNowUs(); }

void LogKeys(const char* what, const uint32_t* keys, int n) {
    for (int i = 0; i == 0 || i < n; i += 24) {
        char b[24 * 9 + 8]; size_t o = 0; b[0] = 0;
        for (int k = i; k < n && k < i + 24; ++k) o += (size_t)snprintf(b + o, sizeof(b) - o, "%08X ", keys[k]);
        LOGI("[Look] keys %s %d-%d: %s\n", what, i, (i + 24 < n ? i + 24 : n) - 1, b);
    }
}

// [Dev] PeerShipLookAfterSec: the look waits N s after this peer's first ghost (the builds before it are the control).
bool LookOn(const Peer& p, uint64_t nowUs) {
#ifdef AC4COOP_DEVTOOLS
    if (const int s = Cfg().devPeerShipLookAfterSec; s > 0) return p.firstGhostUs && nowUs - p.firstGhostUs >= (uint64_t)s * 1000000;
#else
    (void)p; (void)nowUs;
#endif
    return true;
}

// engine/spawnlib provider: game tick, a Jackdaw build's template step, right after sub_469CC0 cleared params+0x14.
uintptr_t Provide(uint32_t tag, uint32_t* hash) {
    if ((tag & 0xFFFFFF00u) != kTagBase || (tag & 0xFFu) >= net::kMaxPeers) return 0;
    Peer& p = g_p[tag & 0xFFu];
    p.tried = 0;
    if (!p.have || !LookOn(p, clock::NowUs())) return 0;
    p.tried = p.hash;   // tried, applied or not: a refused selection is not retried until the partner's changes
    int missed = 0;
    const uintptr_t rs = look::MakeSelector(p.keys, p.n, &missed);
    if (!rs) {
        ++s_refused;
        LOGW("[Look] selector for peer %u refused: %d of %d keys unknown here (hash %08X); the ghost builds without it\n", tag & 0xFFu,
             missed, p.n, p.hash);
        return 0;
    }
    uint32_t back[look::kMaxKeys]; const int bn = look::SelectorKeys(rs, back, look::kMaxKeys);
    ++s_applied; *hash = p.hash;
    LOGI("[Look] selector for peer %u: %08X n %d hash %08X (its own read %d hash %08X) host %llu us\n", tag & 0xFFu, (uint32_t)rs, p.n, p.hash,
         bn, bn >= 0 ? look::Hash(back, bn) : 0u, HostUs());
    return rs;
}

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kPeerShipLook || r.rec.len < kHead || r.peer >= net::kMaxPeers) return;
    net::Reader rd(r.rec.data, r.rec.len);
    if (rd.U8() != kFmt) return;
    const uint32_t ver = rd.U32();
    const uint64_t tpl = rd.U64();
    const int n = rd.U8();
    if (n > look::kMaxKeys || r.rec.len != kHead + 4 * n) return;
    uint32_t keys[look::kMaxKeys];
    for (int i = 0; i < n; ++i) keys[i] = rd.U32();
    if (!rd.ok()) return;
    ++s_rx;
    Peer& p = g_p[r.peer];
    const uint32_t h = look::Hash(keys, n);
    if (p.have && h == p.hash && n == p.n) { p.ver = ver; return; }
    p.have = true; p.ver = ver; p.tpl = tpl; p.n = n; p.hash = h; memcpy(p.keys, keys, 4u * (size_t)n);
    LOGI("[Look] partner %u ver %u n %d hash %08X tpl %016llX (ours %016llX) host %llu us\n", r.peer, ver, n, h,
         (unsigned long long)tpl, (unsigned long long)g_own.tplId, HostUs());
    char what[24]; snprintf(what, sizeof(what), "partner%u", r.peer);
    LogKeys(what, keys, n);
}

void Send(uint64_t nowUs) {
    if (g_own.n < 0 || g_own.bad || net::LivePeers() <= 0) return;
    uint32_t keys[look::kMaxKeys]; int n = g_own.n;
    memcpy(keys, g_own.keys, 4u * (size_t)n);
    int test = 0;
#ifdef AC4COOP_DEVTOOLS
    // [Dev] PeerShipLookTest: the sent sequence rotated by one: the same set (the same look), another order, so a ghost
    // that reads back the receiver's own selection is told apart from one that reads back ours (S-appearance)
    test = Cfg().devPeerShipLookTest;
    if (test && n > 1) { const uint32_t k0 = keys[0]; memmove(keys, keys + 1, 4u * (size_t)(n - 1)); keys[n - 1] = k0; }
#endif
    // [Dev] PeerShipLookDropLast: send without our last N group tags. The selector lists the base tags, then the GroupTags of
    // every owned ship upgrade (engine/shiplook.h; sub_1307850), so the partner's ghost of our Jackdaw is built without our
    // newest N upgrades: a ship that differs from the receiver's own when both copies run one save (S-appearance never
    // showed a visibly different ship). Our own Jackdaw is unchanged; nothing is written to the save.
    if (const int d = Cfg().devPeerShipLookDropLast; d > 0 && n - d >= 1 && (Cfg().devFakeRole == 0 || (Cfg().devFakeRole == 1) == net::IsHost())) {
        static bool logged = false;
        if (!logged) { logged = true; LOGW("[Look] PeerShipLookDropLast %d: sending %d of our %d keys (dropped:)\n", d, n - d, n); LogKeys("dropped", keys + (n - d), d); }
        n -= d;
        test = 100 + d;
    }
    const uint32_t h = look::Hash(keys, n);
    if (h == g_sentHash && nowUs - g_lastSendUs < kSendUs) return;
    if (h != g_sentHash) {
        LOGI("[Look] send ver %u n %d hash %08X (own hash %08X) test %d host %llu us\n", g_ownVer, n, h, g_ownHash, test, HostUs());
        LogKeys("sent", keys, n);
        g_sentHash = h;
    }
    g_lastSendUs = nowUs;
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const size_t off = net::BeginState(w, net::HostNowUs());
    net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x700024u);
    net::Writer rw(r.data, sizeof(r.data));
    rw.U8(kFmt); rw.U32(g_ownVer); rw.U64(g_own.tplId); rw.U8((uint8_t)n);
    for (int i = 0; i < n; ++i) rw.U32(keys[i]);
    r.kind = wire::kPeerShipLook; r.mask = 0; r.len = (uint8_t)rw.size();
    net::AddRecord(w, r);
    net::EndCount(w, off, 1);
    if (net::SendState(body, w.size())) ++s_tx;
}

void ReadOwn(uint64_t nowUs) {
    if (nowUs - g_lastReadUs < kReadUs) return;
    g_lastReadUs = nowUs;
    const look::Own o = look::OwnSelection();
    if (o.n < 0) { g_own.n = -1; return; }
    const uint32_t h = look::Hash(o.keys, o.n);
    if (o.bad != g_ownBadLogged && o.bad) { ++s_bad; LOGW("[Look] self: %d of %d keys do not map back to their entry: not sent\n", o.bad, o.n); }
    g_ownBadLogged = o.bad;
    if (h != g_ownHash || o.n != g_own.n) {
        ++g_ownVer;
        LOGI("[Look] self ver %u n %d hash %08X bad %d tpl %016llX extra +8 %d +14 %d +10 %d host %llu us\n", g_ownVer, o.n, h, o.bad,
             (unsigned long long)o.tplId, o.extra[0], o.extra[1], o.extra[2], HostUs());
        LogKeys("self", o.keys, o.n);
    }
    g_own = o; g_ownHash = h;
}

void ReadBack() {
    const engine::spawnlib::JackReadback& rb = engine::spawnlib::LastJackReadback();
    if (rb.seq == g_rbSeq) return;
    g_rbSeq = rb.seq; ++s_rb;
    const uint32_t peer = rb.tag & 0xFFu;
    const Peer* p = (rb.tag & 0xFFFFFF00u) == kTagBase && peer < (uint32_t)net::kMaxPeers ? &g_p[peer] : nullptr;
    const uint32_t h = rb.n >= 0 ? look::Hash(rb.keys, rb.n) : 0u;
    // the build's slot 33 (sub_5FD690 -> sub_79DD50) may append one key of its own: every partner key present, in order,
    // with at most one extra, also counts (spawnlib DetBuildParams reads after slot 33)
    bool sub = p && p->have && p->n > 0 && rb.n >= p->n && rb.n <= p->n + 1;
    for (int i = 0, j = 0; sub && i < p->n; ++i) { while (j < rb.n && rb.keys[j] != p->keys[i]) ++j; sub = j < rb.n; ++j; }
    const bool match = p && p->have && ((rb.n == p->n && h == p->hash) || sub);
    const bool own = g_own.n >= 0 && rb.n == g_own.n && h == g_ownHash;
    if (match) ++s_rbMatch;
    if (own) ++s_rbOwn;
    LOGI("[Look] ghost readback peer %u seq %u ent %p n %d hash %08X sel %d setHash %08X partner %08X (n %d) own %08X match %d ownMatch %d host %llu us\n",
         peer, rb.seq, rb.ent, rb.n, h, rb.selSet ? 1 : 0, rb.setHash, p && p->have ? p->hash : 0u, p ? p->n : -1, g_ownHash, match ? 1 : 0,
         own ? 1 : 0, HostUs());
    if (rb.n > 0) LogKeys("readback", rb.keys, rb.n);
}

void Tick(void*, uint64_t nowUs) {
    ReadOwn(nowUs);
    Send(nowUs);
    ReadBack();
    for (uint8_t i = 0; i < net::kMaxPeers; ++i) {
        Peer& p = g_p[i];
        if (!peership::GhostEntity(i)) continue;
        if (!p.firstGhostUs) { p.firstGhostUs = nowUs; LOGI("[Look] first ghost of peer %u host %llu us\n", i, HostUs()); }
        if (!p.have || !LookOn(p, nowUs)) continue;
        if (p.tried != p.hash) {   // built without the partner's latest selection: the look turned on, or the partner changed it
            if (nowUs - p.rebuildUs < kRebuildGapUs) continue;
            p.rebuildUs = nowUs;
            if (peership::RebuildGhost(i, "look")) { ++s_rebuilds; LOGI("[Look] rebuild peer %u: built with %08X, partner %08X host %llu us\n", i, p.tried, p.hash, HostUs()); }
            continue;
        }
#ifdef AC4COOP_DEVTOOLS
        // [Dev] PeerShipLookRebuildSec: a ghost wearing the look is rebuilt every N s (S-appearance: the look after a rebuild)
        if (const int s = Cfg().devPeerShipLookRebuildSec; s > 0) {
            if (!p.devRebuildUs) p.devRebuildUs = nowUs;
            if (nowUs - p.devRebuildUs >= (uint64_t)s * 1000000) {
                p.devRebuildUs = nowUs;
                if (peership::RebuildGhost(i, "dev")) { ++s_rebuilds; LOGI("[Look] dev rebuild peer %u host %llu us\n", i, HostUs()); }
            }
        }
#endif
    }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        LOGI("[Stats] shiplook self n=%d hash=%08X bad=%d tx=%u rx=%u applied=%u refused=%u rebuilds=%u readbacks=%u match=%u ownMatch=%u host %llu us\n",
             g_own.n, g_ownHash, g_own.bad, s_tx, s_rx, s_applied, s_refused, s_rebuilds, s_rb, s_rbMatch, s_rbOwn, HostUs());
    }
}

}  // namespace

void Init() {
    if (!Cfg().peerShipLook) return;
    if (!Cfg().peerShip) { LOGW("[Look] PeerShipLook needs PeerShip: off\n"); return; }
    net::OnRecordKind(wire::kPeerShipLook, &OnRec);
    engine::spawnlib::SetJackLook(&Provide);
    if (!engine::spawnlib::InstallLookReadback()) LOGE("[Look] read-back detour NOT installed (0x0046D8E0 differs): read-backs stay -3\n");
    tick::Register("shiplook", 249, &Tick);   // after peership (245): this tick's ghosts
    LOGI("[Look] on (each copy sends its Jackdaw's RowSelector keys; a partner's ghost is built with them)\n");
}

}  // namespace v2::shiplook

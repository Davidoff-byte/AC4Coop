// sync/puppetlook (puppetlook.h).
#include "puppetlook.h"
#include "../engine/gear.h"
#include "../engine/itemtable.h"
#include "kinds.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/shiplook.h"
#include "../core/mem.h"
#include "../net/net.h"

#include <cstring>

namespace v2::puppetlook {
namespace {

constexpr uint64_t kReadUs = 250000, kSendUs = 1000000, kStatsUs = 10000000;   // read 4x a second: a changed outfit is sent within 0.25 s
constexpr uint8_t  kFmt = 1;
constexpr int      kMaxKeys = 52;
constexpr int      kHead = 1 + 4 + 8 + 1;   // fmt | ver | builder id | n

struct Peer { bool have = false; uint32_t ver = 0, hash = 0; uint64_t builder = 0; int n = 0; uint32_t keys[kMaxKeys] = {};
             int nw = 0; uint8_t wtype[8] = {}; uint64_t wmesh[8] = {};
             // [Coop] PuppetWeaponItems (fmt 2 record): worn type -> ItemSettings id; itemState 0 none, 1 new (references
             // taken next tick), 2 compared and logged
             int ni = 0; uint8_t itype[8] = {}; uint64_t item[8] = {}; uint32_t itemHash = 0; int itemState = 0; };
Peer g_p[net::kMaxPeers];
engine::puppet::Look g_own; uint32_t g_ownHash = 0, g_ownVer = 0, g_sentHash = 0;
uint64_t g_lastReadUs = 0, g_lastSendUs = 0, g_lastStatsUs = 0;
uint32_t s_tx = 0, s_rx = 0, s_builds = 0, s_keys = 0, s_builders = 0, s_missed = 0, s_asks = 0;
// [Coop] PuppetWeaponItems: our worn weapons' item ids by WeaponType (stable order), and the measurement's counters
constexpr uint8_t kFmtItems = 2;
int g_ownNi = 0; uint8_t g_ownIType[8] = {}; uint64_t g_ownItem[8] = {}; uint32_t g_ownItemHash = 0, g_sentItemHash = 0;
uint64_t g_lastItemSendUs = 0;
uint32_t s_itemTx = 0, s_itemRx = 0, s_itemSame = 0, s_itemDiff = 0, s_itemUnknown = 0, s_itemLoaded = 0, s_itemNotLoaded = 0;
bool g_ownRead = false;             // our worn weapons were read at least once (n > 0)
uint64_t g_ownFirstUs = 0, g_fakeItem = 0; int g_fakeLogged = 0;

uint32_t HashItems(int n, const uint8_t* t, const uint64_t* id) {
    uint32_t h = 0x811C9DC5u;
    for (int k = 0; k < n; ++k) {
        h ^= t[k]; h *= 0x01000193u;
        for (int b = 0; b < 8; ++b) { h ^= (uint32_t)(id[k] >> (8 * b)) & 0xFFu; h *= 0x01000193u; }
    }
    return h ? h : 1u;
}

// fmt 2: fmt u8 (2) | ver u32 | ni u8 (<= 8) | ni x (u8 WeaponType, u64 ItemSettings id). An older build drops it (fmt != 1).
void OnItems(uint8_t peer, net::Reader& rd, int len) {
    const uint32_t ver = rd.U32(); (void)ver;
    const int ni = rd.U8();
    if (ni > 8 || len != 1 + 4 + 1 + 9 * ni) return;
    uint8_t t[8] = {}; uint64_t id[8] = {};
    for (int k = 0; k < ni; ++k) { t[k] = rd.U8(); id[k] = rd.U64(); }
    if (!rd.ok()) return;
    ++s_itemRx;
    Peer& p = g_p[peer];
    const uint32_t h = HashItems(ni, t, id);
    if (p.itemState && h == p.itemHash) return;
    p.ni = ni; memcpy(p.itype, t, sizeof(t)); memcpy(p.item, id, sizeof(id)); p.itemHash = h; p.itemState = 1;
}

// Tick: the partner's items against ours. A reference of our own per id (engine/puppet HeldResource, vt 0 = any object,
// never a load request) is taken the tick a set arrives; the next tick reads whether each object is loaded here.
void CompareItems(uint8_t peer) {
    Peer& p = g_p[peer];
    if (p.itemState == 1) {
        for (int k = 0; k < p.ni; ++k) if (p.item[k]) (void)engine::puppet::HeldResource(p.item[k], 0, false);
        p.itemState = 3;   // compare on the next tick
        return;
    }
    if (p.itemState != 3) return;
    p.itemState = 2;
    for (int k = 0; k < p.ni; ++k) {
        uint64_t ours = 0;
        for (int j = 0; j < g_ownNi; ++j) if (g_ownIType[j] == p.itype[k]) ours = g_ownItem[j];
        void* const* f = p.item[k] ? engine::puppet::HeldResource(p.item[k], 0, false) : nullptr;
        const void* o = f ? mem::HandleObject(*f) : nullptr;
        const uint32_t vt = o ? mem::ReadOr<uint32_t>((uintptr_t)o, 0) : 0;
        // ours 0 with no own read yet = unknown, not different (integrator run 2026-12-13: the guest compared at 150 s,
        // its own ids came at 199 s, and "same 0" stayed). A change of our own set re-runs this compare (Tick).
        const bool same = ours && ours == p.item[k];
        if (!g_ownRead) ++s_itemUnknown; else if (same) ++s_itemSame; else ++s_itemDiff;
        if (o) ++s_itemLoaded; else ++s_itemNotLoaded;
        LOGI("[GearItem] partner %u type %u item %016llX ours %016llX same %s loaded here %d vt %08X host %llu us\n", peer, p.itype[k],
             (unsigned long long)p.item[k], (unsigned long long)ours, !g_ownRead ? "unknown" : same ? "1" : "0", o ? 1 : 0, vt,
             (unsigned long long)net::HostNowUs());
    }
}

void SendItems(uint64_t nowUs) {
    if (!Cfg().puppetWeaponItems || g_ownNi <= 0 || net::LivePeers() <= 0) return;
    if (g_ownItemHash == g_sentItemHash && nowUs - g_lastItemSendUs < kSendUs) return;
    g_sentItemHash = g_ownItemHash; g_lastItemSendUs = nowUs;
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const size_t off = net::BeginState(w, net::HostNowUs());
    net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x70002Au);
    net::Writer rw(r.data, sizeof(r.data));
    rw.U8(kFmtItems); rw.U32(g_ownVer); rw.U8((uint8_t)g_ownNi);
    for (int k = 0; k < g_ownNi; ++k) { rw.U8(g_ownIType[k]); rw.U64(g_ownItem[k]); }
    r.kind = wire::kPuppetLook; r.mask = 0; r.len = (uint8_t)rw.size();
    net::AddRecord(w, r);
    net::EndCount(w, off, 1);
    if (net::SendState(body, w.size())) ++s_itemTx;
}

uint32_t HashLook(const uint32_t* keys, int n, uint64_t builder, int nw = 0, const uint8_t* wt = nullptr, const uint64_t* wm = nullptr) {
    uint32_t h = engine::shiplook::Hash(keys, n);
    for (int b = 0; b < 8; ++b) { h ^= (uint32_t)(builder >> (8 * b)) & 0xFFu; h *= 0x01000193u; }
    for (int k = 0; k < nw; ++k) {   // [Coop] PuppetWeapons: the worn weapons' meshes are part of the look
        h ^= wt[k]; h *= 0x01000193u;
        for (int b = 0; b < 8; ++b) { h ^= (uint32_t)(wm[k] >> (8 * b)) & 0xFFu; h *= 0x01000193u; }
    }
    return h ? h : 1u;
}

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kPuppetLook || r.rec.len < kHead || r.peer >= net::kMaxPeers) return;
    net::Reader rd(r.rec.data, r.rec.len);
    const uint8_t fmt = rd.U8();
    if (fmt == kFmtItems) { if (Cfg().puppetWeaponItems) OnItems(r.peer, rd, r.rec.len); return; }
    if (fmt != kFmt) return;
    const uint32_t ver = rd.U32();
    const uint64_t builder = rd.U64();
    const int n = rd.U8();
    if (n > kMaxKeys || r.rec.len < kHead + 4 * n) return;
    uint32_t keys[kMaxKeys];
    for (int i = 0; i < n; ++i) keys[i] = rd.U32();
    // [Coop] PuppetWeapons tail (optional): u8 nw | nw x (u8 WeaponType, u64 Visual mesh id)
    int nw = 0; uint8_t wt[8] = {}; uint64_t wm[8] = {};
    if (r.rec.len > kHead + 4 * n) {
        nw = rd.U8();
        if (nw > 8 || r.rec.len != kHead + 4 * n + 1 + 9 * nw) return;
        for (int k = 0; k < nw; ++k) { wt[k] = rd.U8(); wm[k] = rd.U64(); }
    }
    if (!rd.ok()) return;
    ++s_rx;
    Peer& p = g_p[r.peer];
    const uint32_t h = HashLook(keys, n, builder, Cfg().puppetWeapons ? nw : 0, wt, wm);
    if (p.have && h == p.hash) { p.ver = ver; return; }
    p.have = true; p.ver = ver; p.builder = builder; p.n = n; p.hash = h; memcpy(p.keys, keys, 4u * (size_t)n);
    p.nw = nw; memcpy(p.wtype, wt, sizeof(wt)); memcpy(p.wmesh, wm, sizeof(wm));
    for (int k = 0; k < nw; ++k)
        LOGI("[PLook] partner %u weapon type %u mesh %016llX\n", r.peer, wt[k], (unsigned long long)wm[k]);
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
    if (Cfg().puppetWeapons && g_own.nw > 0 && kHead + 4 * g_own.n + 1 + 9 * g_own.nw <= (int)sizeof(r.data)) {
        rw.U8((uint8_t)g_own.nw);
        for (int k = 0; k < g_own.nw; ++k) { rw.U8(g_own.wtype[k]); rw.U64(g_own.wmesh[k]); }
    }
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
            if (Cfg().puppetWeapons) {   // our worn weapons' meshes, in a stable order (by WeaponType)
                engine::gear::Worn w[engine::gear::kMax];
                const int nw = engine::gear::ReadWorn(w);
                for (int t = 0, k = 0; t < 256 && k < 8; ++t)
                    for (int i = 0; i < nw && k < 8; ++i)
                        if (w[i].type == t && w[i].mesh) { o.wtype[k] = (uint8_t)t; o.wmesh[k] = w[i].mesh; o.nw = ++k; }
            }
            if (Cfg().puppetWeaponItems) {   // our worn weapons' item ids, by WeaponType
                engine::gear::Worn w[engine::gear::kMax];
                const int nw = engine::gear::ReadWorn(w);
                int ni = 0; uint8_t it[8] = {}; uint64_t id[8] = {};
                for (int t = 0; t < 256 && ni < 8; ++t)
                    for (int i = 0; i < nw && ni < 8; ++i)
                        if (w[i].type == t && w[i].item) { it[ni] = (uint8_t)t; id[ni] = w[i].item; ++ni; }
                if (ni > 0 && !g_ownRead) { g_ownRead = true; g_ownFirstUs = nowUs; }
                // [Dev] FakeWeaponItemAt: the test rig's weapon change, in what we send only
                if (Cfg().devFakeWeaponItemAt > 0 && Cfg().puppetWeaponTemplates && g_ownRead &&
                    (Cfg().devFakeRole == 0 || (Cfg().devFakeRole == 1) == net::IsHost()) &&
                    nowUs - g_ownFirstUs >= (uint64_t)Cfg().devFakeWeaponItemAt * 1000000ull) {
                    for (int k = 0; k < ni; ++k) {
                        if (it[k] != (uint8_t)Cfg().devFakeWeaponType) continue;
                        if (!g_fakeItem) g_fakeItem = engine::itemtable::OtherLoadedWeapon(it[k], id[k]);
                        if (!g_fakeItem && Cfg().devFakeWeaponAnyItem) {   // any other PlayerWeapons item not loaded here (its type unknown)
                            g_fakeItem = engine::itemtable::OtherUnloadedWeapon(id[k]);
                            if (g_fakeItem && !(g_fakeLogged & 4)) {
                                g_fakeLogged |= 4;
                                LOGI("[GearItem] FAKE: FakeWeaponAnyItem: item %016llX, its entity not loaded here (WeaponType unknown)\n", (unsigned long long)g_fakeItem);
                            }
                        }
                        if (g_fakeItem) {
                            if (!(g_fakeLogged & 1)) LOGI("[GearItem] FAKE: type %u item %016llX sent as %016llX (our player is unchanged)\n",
                                                          it[k], (unsigned long long)id[k], (unsigned long long)g_fakeItem);
                            g_fakeLogged |= 1;
                            id[k] = g_fakeItem;
                        } else if (!(g_fakeLogged & 2)) {
                            g_fakeLogged |= 2;
                            LOGW("[GearItem] FAKE: no other loaded weapon of type %u in the item table (yet)\n", it[k]);
                        }
                    }
                }
                const uint32_t ih = HashItems(ni, it, id);
                if (ih != g_ownItemHash) {
                    for (int k = 0; k < ni; ++k)
                        LOGI("[GearItem] self type %u item %016llX\n", it[k], (unsigned long long)id[k]);
                    for (uint8_t q = 0; q < net::kMaxPeers; ++q) if (g_p[q].itemState == 2) g_p[q].itemState = 3;   // re-compare
                }
                g_ownNi = ni; memcpy(g_ownIType, it, sizeof(it)); memcpy(g_ownItem, id, sizeof(id)); g_ownItemHash = ih;
            }
            const uint32_t h = HashLook(o.keys, o.n, o.builderId, o.nw, o.wtype, o.wmesh);
            if (h != g_ownHash) {
                ++g_ownVer;
                LOGI("[PLook] self ver %u n %d builder %016llX hash %08X host %llu us\n", g_ownVer, o.n, (unsigned long long)o.builderId, h,
                     (unsigned long long)net::HostNowUs());
            }
            g_own = o; g_ownHash = h;
        } else g_own.n = -1;
    }
    Send(nowUs);
    if (Cfg().puppetWeaponTemplates) (void)engine::itemtable::Find();
    if (Cfg().puppetWeaponItems) {
        SendItems(nowUs);
        for (uint8_t i = 0; i < net::kMaxPeers; ++i) CompareItems(i);
    }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        LOGI("[Stats] puppetlook mode=%d self n=%d hash=%08X tx=%u rx=%u builds=%u keys=%u builders=%u missed=%u asks=%u\n", Cfg().puppetLook,
             g_own.n, g_ownHash, s_tx, s_rx, s_builds, s_keys, s_builders, s_missed, s_asks);
        if (Cfg().puppetWeaponItems)
            LOGI("[Stats] gearitem self n=%d tx=%u rx=%u same=%u diff=%u unknown=%u loaded=%u notloaded=%u fake=%016llX\n", g_ownNi, s_itemTx,
                 s_itemRx, s_itemSame, s_itemDiff, s_itemUnknown, s_itemLoaded, s_itemNotLoaded, (unsigned long long)g_fakeItem);
        if (Cfg().puppetWeaponTemplates) {
            const engine::itemtable::Stats t = engine::itemtable::Get();
            LOGI("[Stats] itemtable state=%d walked=%u pages=%u entities=%u weapons=%u ess=%016llX\n", t.state, t.walked, t.pages, t.entities,
                 t.weapons, (unsigned long long)t.essId);
        }
    }
}

}  // namespace

bool Get(uint8_t peer, engine::puppet::Look* out) {
    if (!Cfg().puppetLook || peer >= net::kMaxPeers || !g_p[peer].have) return false;
    const Peer& p = g_p[peer];
    out->n = p.n; memcpy(out->keys, p.keys, 4u * (size_t)p.n); out->builderId = p.builder; out->mode = Cfg().puppetLook;
    out->nw = Cfg().puppetWeapons ? p.nw : 0; memcpy(out->wtype, p.wtype, sizeof(p.wtype)); memcpy(out->wmesh, p.wmesh, sizeof(p.wmesh));
    return true;
}

uint32_t HashOf(uint8_t peer) {
    if (!Cfg().puppetLook || peer >= net::kMaxPeers || !g_p[peer].have) return 0u;
    // [Coop] PuppetWeaponTemplates: a new set of partner weapons rebuilds its body (and so its weapon clones)
    // (only once our own set is known: an unknown "ours" must not pick templates; our own set changing re-decides too)
    const uint32_t h = g_p[peer].hash ^ (Cfg().puppetWeaponTemplates && g_p[peer].itemState && g_ownRead
                                         ? (g_p[peer].itemHash ^ g_ownItemHash) * 0x9E3779B1u : 0u);
    return h ? h : 1u;
}

int Items(uint8_t peer, uint8_t types[8], uint64_t items[8]) {
    if (!Cfg().puppetLook || !Cfg().puppetWeaponItems || peer >= net::kMaxPeers || !g_p[peer].itemState) return 0;
    const Peer& p = g_p[peer];
    memcpy(types, p.itype, 8); memcpy(items, p.item, 8 * sizeof(uint64_t));
    return p.ni;
}

bool OwnItemsKnown() { return g_ownRead; }

uint64_t OwnItem(uint8_t type) {
    for (int k = 0; k < g_ownNi; ++k) if (g_ownIType[k] == type) return g_ownItem[k];
    return 0;
}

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

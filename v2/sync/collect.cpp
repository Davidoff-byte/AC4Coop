// sync/collect (collect.h): [Log] CollectProbe (log-only) and [Coop] SharedCollect.
// Probe lines (game tick):
//   [Collect] fire  <kind> owner <p> vt <vt> id <objId> idx <i> (<name>) flags <f> ev <evVt> b <16 bytes> arg <a> ret <r> ret2 <r2>
//                   tid <t> ent <e> pos (x, y, z) d <m from our player> host <us>
//   [Collect] add   type <t> count <n> mine <0|1> a b c result ret tid host <us>   (the inventory adder sub_19DB360)
//   [Collect] census n=<all> chest=.. spawned=.. page=.. ... ; then one line per object within 400 m (cap 80)
//   [Collect] trig  collected / lost / item / chestOpen indices (once they are registered)
#include "collect.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../sdk/player.h"
#include "kinds.h"
#include "../net/net.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace v2::collect {
namespace {
namespace ec = sdk::player::collect;

constexpr uint64_t kCensusFirstUs = 20000000, kCensusEveryUs = 30000000, kStatsUs = 10000000;
constexpr float    kNearM = 400.0f;
constexpr int      kCensusLines = 80;
constexpr uint32_t kFireLineCap = 6000, kAddLineCap = 3000;

uint64_t g_inWorldUs = 0, g_lastCensusUs = 0, g_lastStatsUs = 0;
bool     g_censusPending = false, g_trigShown = false;
uint32_t g_gen = 0;
uint32_t s_fires = 0, s_fireLines = 0, s_adds = 0, s_addMine = 0, s_addLines = 0, s_census = 0;

unsigned long long HostUs() { return (unsigned long long)net::HostNowUs(); }

const char* TrigName(uint16_t idx, uint16_t flags) {
    if (flags & 1) return "event";
    if (idx && idx == ec::TrigCollected()) return "Collected";
    if (idx && idx == ec::TrigLost()) return "Lost";
    if (idx && idx == ec::TrigItemCollected()) return "ItemCollected";
    if (idx && idx == ec::TrigChestOpen()) return "chestOpen";
    return "-";
}

bool PlayerPos(float p[3]) { return ec::EntPos(ec::PlayerEntity(), p); }

// Home: the first position the census saw for each logic object since the world loaded. A shanty page flies off when a
// player comes near, so its position at the take is not where the partner's page rests; both copies saw it at home.
struct Home { uint32_t owner; float p[3]; };
constexpr int kHomes = 128;
Home g_home[kHomes]; int g_nHome = 0;
const float* HomeOf(const void* owner) {
    for (int i = 0; i < g_nHome; ++i) if (g_home[i].owner == (uint32_t)(uintptr_t)owner) return g_home[i].p;
    return nullptr;
}
void NoteHome(uint32_t owner, const float p[3]) {
    if (HomeOf((const void*)(uintptr_t)owner) || g_nHome >= kHomes) return;
    g_home[g_nHome].owner = owner; memcpy(g_home[g_nHome].p, p, 12); ++g_nHome;
}
float Dist(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The trigger index a plain trigger carries is minted per process (sub_9F17B0: word_27F63F8++, called by each class's
// statechart builder on its first object), so it names no role across copies. A role is the global the builder stored the
// index in: find every dword in the builders' global band equal to idx (probe aid; a small idx can match unrelated data).
int GlobalsOf(uint16_t idx, uint32_t* out, int cap) {
    static uint8_t buf[0x10000];
    int n = 0;
    for (uint32_t a = 0x04DD0000u; a < 0x04F00000u && n < cap; a += sizeof(buf)) {
        if (!mem::Read((const void*)(uintptr_t)a, buf, sizeof(buf))) continue;
        for (uint32_t i = 0; i < sizeof(buf) && n < cap; i += 4) {
            uint32_t v; memcpy(&v, buf + i, 4);
            if (v == idx) out[n++] = a + i;
        }
    }
    return n;
}

// ---- SharedCollect: the sender ----------------------------------------------------------------------------------------
// Our copy's plain triggers on collectible owners (the last 15 s), so a take can send the chain that led to it.
struct Hist { void* owner; uint32_t vt; uint16_t idx; uint64_t us; };
constexpr int kHist = 128;
Hist     g_hist[kHist]; int g_histHead = 0;
constexpr uint64_t kChainUs = 15000000, kFindUs = 60000000, kRecentUs = 180000000;
constexpr int kMaxRoles = 11;   // payload: seq u32, kind u8, n u8, pos 3 x f32, n x role u32 = 18 + 44 = 62 <= 64
uint32_t g_seq = 0;
// Identity is the logic object's entity position (engine/collect.h: GetObjectID is not shared across copies); two takes
// within kSameM are the same object. Positions this copy sent or applied in the last kRecentUs: never sent again (no echo
// of an applied take), never applied twice.
constexpr float kSameM = 1.0f;
struct Recent { float p[3]; uint64_t us; };
constexpr int kRecent = 64;
Recent   g_recent[kRecent]; int g_recentHead = 0;
uint32_t s_sent = 0, s_sendNoId = 0, s_rx = 0, s_rxDup = 0, s_rxEcho = 0, s_applied = 0, s_notFound = 0, s_bad = 0;

bool IsRecent(const float p[3], uint64_t now) {
    for (const Recent& r : g_recent) if (r.us && now - r.us < kRecentUs && Dist(r.p, p) <= kSameM) return true;
    return false;
}
void MarkRecent(const float p[3], uint64_t now) {
    Recent& r = g_recent[g_recentHead]; memcpy(r.p, p, 12); r.us = now; g_recentHead = (g_recentHead + 1) % kRecent;
}

bool IsCollTrig(uint16_t idx) {
    return idx && (idx == ec::TrigCollected() || idx == ec::TrigLost() || idx == ec::TrigItemCollected());
}

// A trigger index -> the global its builder stored it in: the chest's table first, then any unique dword in the band.
uint32_t RoleOf(uint16_t idx) {
    for (uint32_t g = ec::kChestTrigFirst; g <= ec::kChestTrigLast; g += 4)
        if ((uint16_t)mem::ReadOr<uint32_t>(g, 0) == idx && mem::ReadOr<uint32_t>(g, 0) == idx) return g;
    uint32_t g[2]; const int n = GlobalsOf(idx, g, 2);
    return n == 1 ? g[0] : 0;
}

void Send(void* owner, uint32_t vt, uint64_t nowUs) {
    float pos[3];
    if (const float* h = HomeOf(owner)) memcpy(pos, h, 12);
    else if (!ec::OwnerPos(owner, vt, pos)) { ++s_sendNoId; LOGI("[Collect] take with no entity position: owner %p vt %08X (not sent)\n", owner, vt); return; }
    const uint64_t id = ec::PosKey(pos);
    if (IsRecent(pos, nowUs)) {
        LOGI("[Collect] take at (%.2f, %.2f, %.2f): applied or sent here lately, not sent\n", pos[0], pos[1], pos[2]);
        return;
    }
    MarkRecent(pos, nowUs);
    const ec::Kind k = ec::KindOf(vt);
    uint32_t roles[kMaxRoles]; uint16_t idxs[kMaxRoles]; int n = 0;
    for (int j = 0; j < kHist && n < kMaxRoles; ++j) {   // oldest first
        const Hist& h = g_hist[(g_histHead + j) % kHist];
        if (h.owner != owner || h.vt != vt || !h.idx || nowUs - h.us > kChainUs || IsCollTrig(h.idx)) continue;
        idxs[n] = h.idx; roles[n] = RoleOf(h.idx); ++n;
        if (k == ec::kChest && h.idx == ec::TrigChestOpen()) break;   // the open state's own enter does the rest
    }
    net::Event ev; ev.type = wire::kCollect; ev.netId = 0;
    net::Writer w(ev.data, sizeof(ev.data));
    const uint32_t seq = ++g_seq;
    w.U32(seq); w.U8((uint8_t)k); w.U8((uint8_t)n); w.F32(pos[0]); w.F32(pos[1]); w.F32(pos[2]);
    for (int j = 0; j < n; ++j) w.U32(roles[j]);
    ev.len = (uint8_t)w.size();
    const bool ok = net::LivePeers() > 0 && net::PostEvent(net::kAllPeers, ev);
    if (ok) ++s_sent;
    char chain[160]; int at = 0; chain[0] = 0;
    for (int j = 0; j < n && at < (int)sizeof(chain) - 24; ++j) at += _snprintf_s(chain + at, sizeof(chain) - at, _TRUNCATE, " %u@%08X", idxs[j], roles[j]);
    LOGI("[Collect] sent %s id %016llX pos (%.2f, %.2f, %.2f) seq %u chain%s posted %d host %llu us\n", ec::KindName(k), (unsigned long long)id,
         pos[0], pos[1], pos[2], seq, n ? chain : " none", ok ? 1 : 0, HostUs());
}

// ---- SharedCollect: the receiver -------------------------------------------------------------------------------------
constexpr uint64_t kSpawnWaitUs = 900000000;   // 15 min: a held Spawned apply (no entity on this copy yet)
struct Pending { bool used, waitLogged; uint8_t peer; uint32_t seq; float pos[3]; uint64_t id; uint8_t kind; uint8_t n; uint32_t roles[kMaxRoles]; uint64_t t0; };
constexpr int kPending = 16;
Pending  g_pend[kPending];
struct Seen { uint8_t peer; uint32_t seq; };
Seen     g_seen[128]; int g_seenHead = 0;

void OnCollect(const net::InEvent& in) {
    net::Reader rd(in.ev.data, in.ev.len);
    Pending p{}; p.used = true; p.peer = in.peer;
    p.seq = rd.U32(); p.kind = rd.U8(); p.n = rd.U8(); p.pos[0] = rd.F32(); p.pos[1] = rd.F32(); p.pos[2] = rd.F32();
    if (!rd.ok() || p.n > kMaxRoles || !std::isfinite(p.pos[0] + p.pos[1] + p.pos[2])) { ++s_bad; return; }
    p.id = ec::PosKey(p.pos);
    for (int j = 0; j < p.n; ++j) p.roles[j] = rd.U32();
    if (!rd.ok()) { ++s_bad; return; }
    ++s_rx;
    for (const Seen& s : g_seen) if (s.seq == p.seq && s.peer == p.peer && s.seq) { ++s_rxDup; return; }
    g_seen[g_seenHead] = Seen{ p.peer, p.seq }; g_seenHead = (g_seenHead + 1) % 128;
    if (!Cfg().sharedCollect) return;
    p.t0 = 0;   // set by the tick (its clock)
    for (Pending& q : g_pend) if (!q.used) { q = p; return; }
    LOGI("[Collect] apply from peer %u seq %u: queue full, dropped\n", p.peer, p.seq);
}

// The concrete logic object of this kind nearest pos (within kSameM) among the last census.
void* Find(const float pos[3], uint8_t kind, uint32_t* vtOut, float* dOut) {
    int n = 0;
    if (!ec::CensusDone(&n)) return nullptr;
    const ec::Obj* o = ec::CensusObjs();
    void* best = nullptr; float bestD = kSameM;
    for (int i = 0; i < n; ++i) {
        if (o[i].concrete) continue;   // the concrete itself is listed too when its own vtable matched the scan
        if ((uint8_t)ec::KindOf(o[i].vt) != kind) continue;
        float p[3];
        if (const float* h = HomeOf((const void*)(uintptr_t)o[i].ptr)) memcpy(p, h, 12);
        else if (!ec::OwnerPos((void*)(uintptr_t)o[i].ptr, o[i].vt, p)) continue;
        const float d = Dist(p, pos);
        if (d <= bestD) { bestD = d; best = (void*)(uintptr_t)o[i].ptr; *vtOut = o[i].vt; }
    }
    if (best) *dOut = bestD;
    return best;
}

void Apply(uint64_t nowUs) {
    for (Pending& p : g_pend) {
        if (!p.used) continue;
        if (!p.t0) p.t0 = nowUs;
        if (IsRecent(p.pos, nowUs)) {
            ++s_rxEcho; p.used = false;
            LOGI("[Collect] apply from peer %u seq %u %s id %016llX: taken here already (sent or applied), skipped\n", p.peer, p.seq,
                 ec::KindName((ec::Kind)p.kind), (unsigned long long)p.id);
            continue;
        }
        uint32_t vt = 0; float dm = -1.0f;
        void* owner = Find(p.pos, p.kind, &vt, &dm);
        if (!owner) {
            if (nowUs - p.t0 < kFindUs) { if (!g_censusPending) { g_censusPending = true; ec::StartCensus(); } continue; }
            ++s_notFound; p.used = false;
            LOGI("[Collect] apply from peer %u seq %u %s id %016llX: found 0 ok 0 (not in the census for %llu s) host %llu us\n", p.peer, p.seq,
                 ec::KindName((ec::Kind)p.kind), (unsigned long long)p.id, (unsigned long long)(kFindUs / 1000000), HostUs());
            continue;
        }
        // A Spawned reacts to its "player in range" trigger (0x04E1B2E8, posted by 0x017E0020 from the entity +0xE8 and
        // radius +0xEC) only once its entity exists, i.e. near a player of this copy (S-collect run 10: posted with entity 0,
        // nothing followed). Hold the apply until this copy's entity spawned, up to kSpawnWaitUs.
        if (p.kind == ec::kSpawned && !ec::EntityOf(owner, vt)) {
            if (nowUs - p.t0 < kSpawnWaitUs) {
                if (!p.waitLogged) {
                    p.waitLogged = true;
                    LOGI("[Collect] apply from peer %u seq %u spawned id %016llX: found 1 owner %p, no entity here yet: held until it spawns host %llu us\n",
                         p.peer, p.seq, (unsigned long long)p.id, owner, HostUs());
                }
                continue;
            }
            ++s_notFound; p.used = false;
            LOGI("[Collect] apply from peer %u seq %u spawned id %016llX: found 1 ok 0 (no entity here for %llu s) host %llu us\n", p.peer, p.seq,
                 (unsigned long long)p.id, (unsigned long long)(kSpawnWaitUs / 1000000), HostUs());
            continue;
        }
        MarkRecent(p.pos, nowUs);   // before the fires: the take they cause here is not sent back
        int fired = 0, unmapped = 0; bool open = false;
        char chain[160]; int at = 0; chain[0] = 0;
        for (int j = 0; j < p.n; ++j) {
            const uint16_t idx = p.roles[j] ? (uint16_t)mem::ReadOr<uint32_t>(p.roles[j], 0) : 0;
            if (!idx) { ++unmapped; continue; }
            if (ec::FireTrigger(owner, vt, idx)) ++fired;
            if (idx == ec::TrigChestOpen()) open = true;
            if (at < (int)sizeof(chain) - 24) at += _snprintf_s(chain + at, sizeof(chain) - at, _TRUNCATE, " %u@%08X", idx, p.roles[j]);
        }
        if (p.kind == ec::kChest && !open && ec::TrigChestOpen()) {   // the chest's open trigger closes every chain
            if (ec::FireTrigger(owner, vt, ec::TrigChestOpen())) ++fired;
            if (at < (int)sizeof(chain) - 24) at += _snprintf_s(chain + at, sizeof(chain) - at, _TRUNCATE, " %u(open)", ec::TrigChestOpen());
        }
        ++s_applied; p.used = false;
        LOGI("[Collect] apply from peer %u seq %u %s id %016llX: found 1 owner %p dm %.2f fired %d unmapped %d chain%s ok %d host %llu us\n", p.peer,
             p.seq, ec::KindName((ec::Kind)p.kind), (unsigned long long)p.id, owner, dm, fired, unmapped, at ? chain : " none", fired > 0 ? 1 : 0, HostUs());
    }
}

void Fires(uint64_t nowUs) {
  for (int round = 0; round < 16; ++round) {   // empty the ring (512 deep) each tick
    ec::Fire f[64];
    const int n = ec::DrainFires(f, 64);
    if (!n) return;
    float me[3] = {}; const bool haveMe = PlayerPos(me);
    for (int i = 0; i < n; ++i) {
        ++s_fires;
        const ec::Fire& x = f[i];
        const ec::Kind k = ec::KindOf(x.ownerVt);
        const bool concrete = k != ec::kNone && k != ec::kCollectable && k != ec::kConcrete;
        if (concrete && !(x.flags & 1)) {
            g_hist[g_histHead] = Hist{ x.owner, x.ownerVt, x.idx, nowUs }; g_histHead = (g_histHead + 1) % kHist;
            // the take: a chest's ItemCollected (its Collected also comes from the v28 branch); another kind's ItemCollected
            // or Collected, whichever its chart fires (the recent ring drops the second)
            const bool take = x.idx && (x.idx == ec::TrigItemCollected() || (k != ec::kChest && x.idx == ec::TrigCollected()));
            if (Cfg().sharedCollect && take) Send(x.owner, x.ownerVt, nowUs);
        }
        if (!Cfg().logCollectProbe || s_fireLines >= kFireLineCap) continue;
        // an IGcLCollectable (outer) line carries its concrete's id (ConcreteLogic +0x70, deserialiser 0x1A24150)
        void* idOwner = x.owner; uint32_t idVt = x.ownerVt;
        if (k == ec::kCollectable) {
            const uint32_t c = mem::ReadOr<uint32_t>((uintptr_t)x.owner + 0x70, 0);
            if (c) { idOwner = (void*)(uintptr_t)c; idVt = mem::ReadOr<uint32_t>(c, 0); }
        }
        const uint32_t ent = ec::EntityOf(idOwner, idVt);
        float p[3] = {}; const bool hp = ec::OwnerPos(idOwner, idVt, p);
        // a flood guard: always the named triggers, the chest event and anything within 20 m of our player; else the first
        // 20 of each (owner vt, idx, flags, event vt)
        const bool named = (x.flags & 1) ? x.evVt == 0x02687938u : (IsCollTrig(x.idx) || (x.idx && x.idx == ec::TrigChestOpen()));
        const bool isNear = hp && haveMe && Dist(p, me) <= 20.0f;
        if (!named && !isNear) {
            const uint32_t key = x.ownerVt * 2654435761u ^ ((uint32_t)x.idx << 16 | x.flags) ^ x.evVt;
            static uint32_t s_key[512], s_cnt[512];
            uint32_t slot = key % 512;
            while (s_key[slot] && s_key[slot] != key) slot = (slot + 1) % 512;
            if (!s_key[slot]) s_key[slot] = key;
            if (++s_cnt[slot] > 20) continue;
        }
        ++s_fireLines;
        const float* home = HomeOf(idOwner);   // the key of the place it rests (a page flies off; see Home)
        const uint64_t id = home ? ec::PosKey(home) : hp ? ec::PosKey(p) : 0;
        char b[40]; static const char* hx = "0123456789ABCDEF";
        for (int j = 0; j < 16; ++j) { b[2 * j] = hx[x.evBytes[j] >> 4]; b[2 * j + 1] = hx[x.evBytes[j] & 15]; }
        b[32] = 0;
        LOGI("[Collect] fire %s owner %p vt %08X id %016llX idx %u (%s) flags %04X ev %08X obj %08X b %s arg %d ret %08X ret2 %08X tid %u ent %08X pos (%.2f, %.2f, %.2f) d %.1f host %llu us\n",
             ec::KindName(k == ec::kNone ? ec::kOther : k), x.owner, x.ownerVt, (unsigned long long)id, x.idx, TrigName(x.idx, x.flags), x.flags,
             x.evVt, x.evObj, x.evObj ? b : "-", x.arg, x.ret, x.ret2, x.tid, ent, p[0], p[1], p[2], (hp && haveMe) ? Dist(p, me) : -1.0f, HostUs());
        if (!(x.flags & 1) && x.idx >= 16 && k != ec::kNone) {
            static uint16_t s_seenIdx[256]; static int s_nSeen = 0;
            bool seen = false;
            for (int j = 0; j < s_nSeen; ++j) if (s_seenIdx[j] == x.idx) { seen = true; break; }
            if (!seen && s_nSeen < 256) {
                s_seenIdx[s_nSeen++] = x.idx;
                uint32_t g[6]; const int ng = GlobalsOf(x.idx, g, 6);
                LOGI("[Collect] idx %u globals %d: %08X %08X %08X %08X %08X %08X\n", x.idx, ng, ng > 0 ? g[0] : 0, ng > 1 ? g[1] : 0,
                     ng > 2 ? g[2] : 0, ng > 3 ? g[3] : 0, ng > 4 ? g[4] : 0, ng > 5 ? g[5] : 0);
            }
        }
    }
  }
}

void Adds() {
    ec::Add a[64];
    const int n = ec::DrainAdds(a, 64);
    if (!n) return;
    const uint32_t mine = ec::InventoryHandle(ec::PlayerEntity());
    for (int i = 0; i < n; ++i) {
        ++s_adds;
        const bool m = mine && a[i].h == mine;
        if (m) ++s_addMine;
        if (s_addLines >= kAddLineCap) continue;
        ++s_addLines;
        LOGI("[Collect] add type %d count %d mine %d h %08X a %d b %d c %d result %d ret %08X tid %u host %llu us\n", a[i].type, a[i].count,
             m ? 1 : 0, a[i].h, a[i].a, a[i].b, a[i].c, a[i].result, a[i].ret, a[i].tid, HostUs());
    }
}

void CensusReport() {
    int n = 0;
    if (!ec::CensusDone(&n)) return;
    g_censusPending = false;
    ++s_census;
    const ec::Obj* o = ec::CensusObjs();
    int per[ec::kOther + 1] = {};
    float me[3] = {}; const bool haveMe = PlayerPos(me);
    int lines = 0;
    // the per-object lines only when the set of objects within kNearM changed (an id sum), so a 30 s census stays quiet
    uint64_t sum = 0;
    for (int i = 0; i < n; ++i) {
        void* c = (void*)(uintptr_t)(o[i].concrete ? o[i].concrete : o[i].ptr);
        const uint32_t cv = o[i].concrete ? mem::Vtable(c) : o[i].vt;
        float p[3] = {};
        if (haveMe && ec::OwnerPos(c, cv, p) && Dist(p, me) > kNearM) continue;
        sum += (uint64_t)o[i].ptr * 2654435761u + o[i].vt;
    }
    static uint64_t s_lastSum = 0;
    if (sum == s_lastSum) lines = kCensusLines;   // unchanged: no per-object lines
    s_lastSum = sum;
    for (int i = 0; i < n; ++i) {
        const bool isColl = o[i].concrete != 0;
        void* conc = (void*)(uintptr_t)(isColl ? o[i].concrete : o[i].ptr);
        const uint32_t cvt = isColl ? mem::Vtable(conc) : o[i].vt;
        const ec::Kind k = ec::KindOf(cvt);
        if (!isColl) ++per[k]; else ++per[ec::kCollectable];
        const uint32_t ent = ec::EntityOf(conc, cvt);
        float p[3] = {}; const bool hp = ec::OwnerPos(conc, cvt, p);   // a Spawned: its spec point (engine/collect.h SpecPos)
        const float d = (hp && haveMe) ? Dist(p, me) : -1.0f;
        if (hp && !isColl) NoteHome(o[i].ptr, p);
        if (k == ec::kSpawned && !isColl) {   // probe aid, every distance: the spec point's frame and the spawned entity's offset
            static uint32_t s_sp[64][2]; static int s_nsp = 0;   // (object, entity) last printed: a line when either is new
            int j = 0; while (j < s_nsp && s_sp[j][0] != o[i].ptr) ++j;
            if (j == s_nsp && s_nsp < 64) { s_sp[s_nsp][0] = o[i].ptr; s_sp[s_nsp][1] = 0xFFFFFFFFu; ++s_nsp; }
            if (j < s_nsp && s_sp[j][1] != ent) {
                s_sp[j][1] = ent;
                float sp[3] = {}, ep[3] = {}; uint32_t avt = 0;
                const int fr = ec::SpecPos(conc, cvt, sp, &avt);
                const bool he = ec::EntPos(ent, ep);
                LOGI("[Collect] spec spawned %08X frame %d anchor vt %08X id %016llX pos (%.2f, %.2f, %.2f) d %.1f ent %08X entPos (%.2f, %.2f, %.2f) entToSpec %.2f\n",
                     o[i].ptr, fr, avt, (unsigned long long)((fr == 1 || fr == 3) ? ec::PosKey(sp) : 0), sp[0], sp[1], sp[2],
                     (haveMe && (fr == 1 || fr == 3)) ? Dist(sp, me) : -1.0f, ent, ep[0], ep[1], ep[2],
                     (he && (fr == 1 || fr == 3)) ? Dist(sp, ep) : -1.0f);
            }
        }
        if (lines >= kCensusLines || (hp && haveMe && d > kNearM)) continue;
        ++lines;
        LOGI("[Collect] census %s %s %08X vt %08X id %016llX concrete %08X (%s) ent %08X pos (%.2f, %.2f, %.2f) d %.1f\n",
             isColl ? "collectable" : "concrete", ec::KindName(k), o[i].ptr, o[i].vt,
             (unsigned long long)(hp ? ec::PosKey(p) : 0), o[i].concrete, ec::KindName(k), ent, p[0], p[1], p[2], d);
        if (!ent || k == ec::kChest) {   // probe aid: entities this object (and its statechart runtime +0x20) names
            uint32_t c[6][2]; const uint32_t rt = mem::ReadOr<uint32_t>(o[i].ptr + 0x20, 0);
            int nc = ec::EntityScan((const void*)(uintptr_t)o[i].ptr, ec::SizeOf(o[i].vt), c, 4);
            const int nObj = nc;
            if (rt) { uint32_t r[2][2]; const int nr = ec::EntityScan((const void*)(uintptr_t)rt, 0x100, r, 2);
                      for (int j = 0; j < nr && nc < 6; ++j) { c[nc][0] = r[j][0] | 0x40000000u; c[nc][1] = r[j][1]; ++nc; } }
            for (int j = 0; j < nc; ++j) {
                float q[3] = {}; const bool hq = ec::EntPos(c[j][1], q);
                LOGI("[Collect] scan %s %08X %s+%03X%s ent %08X pos (%.2f, %.2f, %.2f) d %.1f\n", ec::KindName(k), o[i].ptr,
                     j < nObj ? "obj" : "rt", c[j][0] & 0xFFFF, (c[j][0] & 0x80000000u) ? " (handle)" : "", c[j][1], q[0], q[1], q[2],
                     (hq && haveMe) ? Dist(q, me) : -1.0f);
            }
        }
    }
    LOGI("[Collect] census #%u n=%d collectable=%d chest=%d spawned=%d page=%d domino=%d supply=%d spawnedInteract=%d host %llu us\n", s_census, n,
         per[ec::kCollectable], per[ec::kChest], per[ec::kSpawned], per[ec::kPage], per[ec::kDomino], per[ec::kSupply], per[ec::kSpawnedInteract], HostUs());
}

void Tick(void*, uint64_t nowUs) {
    if (tick::WorldGen() != g_gen) { g_gen = tick::WorldGen(); g_inWorldUs = nowUs; g_lastCensusUs = 0; g_nHome = 0; }
    Fires(nowUs);
    if (Cfg().logCollectProbe) Adds(); else { ec::Add a[64]; while (ec::DrainAdds(a, 64) == 64) {} }
    if (Cfg().sharedCollect) Apply(nowUs);
    if (!g_trigShown && ec::TrigCollected() && ec::TrigChestOpen()) {
        g_trigShown = true;
        LOGI("[Collect] trig collected %u lost %u item %u chestOpen %u\n", ec::TrigCollected(), ec::TrigLost(), ec::TrigItemCollected(), ec::TrigChestOpen());
    }
    if (g_censusPending) CensusReport();
    else if (nowUs - g_inWorldUs >= kCensusFirstUs && (!g_lastCensusUs || nowUs - g_lastCensusUs >= kCensusEveryUs)) {
        g_lastCensusUs = nowUs; g_censusPending = true; ec::StartCensus();
    }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        LOGI("[Stats] collect fires=%u lines=%u adds=%u mine=%u census=%u dropped=%u sent=%u noId=%u rx=%u dup=%u echo=%u applied=%u notFound=%u bad=%u\n",
             s_fires, s_fireLines, s_adds, s_addMine, s_census, ec::ProbeDropped(), s_sent, s_sendNoId, s_rx, s_rxDup, s_rxEcho, s_applied,
             s_notFound, s_bad);
    }
}

}  // namespace

void Init() {
    if (!Cfg().logCollectProbe && !Cfg().sharedCollect) return;
    ec::SetCoordEntity(Cfg().collectCoordEntity != 0);
    const bool ok = ec::InstallProbe();
    LOGI("[Collect] probe hooks (0x00A00FD0 statechart deliver, 0x019DB360 inventory add) %s\n", ok ? "installed" : "NOT installed");
    if (!ok) return;
    if (Cfg().sharedCollect) net::OnEventType(wire::kCollect, &OnCollect);   // inert when net::Start failed (no events arrive)
    tick::Register("collect", 268, &Tick);
    LOGI("[Collect] on: probe %d share %d\n", Cfg().logCollectProbe, Cfg().sharedCollect);
}

}  // namespace v2::collect

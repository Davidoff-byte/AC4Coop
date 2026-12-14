// sync/guards (docs/v2/design/phase3-combat.md 3a): the host's guards on every guest.
//  Host: every 50 ms, the fighter NPCs within SyncRadiusM of the host player or a guest's avatar (engine/npc Scan).
//    Each gets a NetId (owner 0) keyed by its objId; kGuardSpawned (objId, arch, position) when it enters sync,
//    kGuardRemoved after 10 s unseen; kGuard records (pose, health, stage, action) every scan.
//  Guest: each Spawned guard is bound to a local body (same arch, nearest within 12 m; v1 BindLock: a live link is never
//    re-pointed and one body never plays two guards). The tick samples the guard's interpolation buffer at host now -
//    GuardDelayMs and publishes a plan; the body's own Human update takes it (behaviour off, drive off), writes the
//    matrix and plays the host's action on a change (one writer, R8). Removed / link loss releases the body to its AI.
#include "guards.h"
#include "guard_wire.h"
#include "avatar.h"
#include "combat.h"
#include "kinds.h"
#include "../core/clock.h"
#include "../core/mem.h"
#include "../core/config.h"
#include "../core/dbuf.h"
#include "../core/interp.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../sdk/coop.h"
#include "../sdk/ai.h"
#include "../sdk/drive.h"
#include "../sdk/entity.h"
#include "../sdk/spawn.h"
#include "../net/net.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>

namespace v2::guards {
namespace {

constexpr int      kMax = 128;
constexpr uint64_t kScanUs = 50000;          // 20 Hz, time-based (v1 SnapshotHz 20 ran at 10 Hz: every 6th frame)
constexpr uint64_t kUnseenUs = 10000000;     // v1: a slot is released after 10 s unseen
constexpr float    kBindRadiusM = 12.0f;     // v1 BindRadiusM tpl 12 (s3-guard-identity: nobod 101 -> 0)
constexpr float    kBindWideM = 40.0f;       // v2, Havana (S-combat runs 15-18): patrols and crowds are each copy's own, so a
                                             // copy with no same-class body within 12 m takes the nearest free one within 40 m
                                             // (it is driven to the host's position); an unbound soldier keeps its own AI here
constexpr int64_t  kExtrapUs = 100000;       // v1 GuardExtrapMs 100
constexpr float    kSnapM = 5.0f;            // v1: physics only on a > 5 m jump
constexpr uint64_t kBindEveryUs = 250000;    // v1 WideBindPrepass 4 Hz
constexpr float    kKeyBindM = 80.0f;        // GuardKeyBind: where a keyed copy looks for its key's local body (around the host
                                             // guard; patrols walk away from their spawn point). Bodies() keeps <= 256

// ---- wire (sync/guard_wire.h) ---------------------------------------------------------------------------------------
using guardwire::Encode;
using guardwire::Decode;
using Rx = guardwire::Rx;

// ---- host ----------------------------------------------------------------------------------------------------------
struct HostGuard { bool used; uint64_t objId; uint32_t netId; uint64_t lastSeenUs; void* ent; uint8_t dead;
                   uint32_t dmgTotal; int dmgApplied; uint32_t handle;
                   uint64_t key; uint8_t keyKind; bool keyFound; };  // GuardKeyBind: engine/spawnkey of ent (kind 4 = crew)   // dmg*: the guest's permille total and the life
                                                                            // it cost here; handle: ent's own (npc::StillIs)
HostGuard g_host[kMax];
uint32_t  g_counter = 0;
uint64_t  g_lastScanUs = 0;
uint32_t  h_scanned = 0, h_sent = 0, h_spawned = 0, h_removed = 0, h_full = 0, h_killed = 0, h_dmgApplied = 0, h_dmgKills = 0,
          h_dmgUnresolved = 0, h_dmgDead = 0, h_keyLate = 0;
sdk::ai::Guard g_scan[kMax];
int g_scanN = 0;   // rows of g_scan filled by the last scan (audit 2026-12-08: PoseLog read stale rows past it)

HostGuard* HostFind(uint64_t objId) { for (HostGuard& h : g_host) if (h.used && h.objId == objId) return &h; return nullptr; }

// A reload frees every body (tick.h WorldGen). The host keeps each guard's NetId (keyed by objId) and drops its body until
// the next scan finds the new one; the guest drops its copies' bodies (no engine call) and binds them again. Tick only.
uint32_t g_gen = 0, g_reloads = 0;
void CheckGen();
bool g_announced[net::kMaxPeers] = {};   // a peer that joined got kGuardSpawned for every guard already in sync

void PostSpawned(uint8_t peer, const HostGuard& h, uint16_t arch, const float pos[3]) {
    net::Event e; e.type = wire::kGuardSpawned; e.netId = h.netId;
    net::Writer ew(e.data, sizeof(e.data));
    ew.U64(h.objId); ew.U16(arch); for (int k = 0; k < 3; ++k) ew.F32(pos[k]);
    if (h.keyFound) { ew.U64(h.key); ew.U8(h.keyKind); }   // GuardKeyBind: + key u64 | kind u8 (absent = not known yet)
    e.len = (uint8_t)ew.size();
    net::PostEvent(peer, e);
}

void HostTick(uint64_t nowUs) {
    CheckGen();
    if (Cfg().guardKeyBind) sdk::spawn::keys::Drain();
    if (nowUs - g_lastScanUs < kScanUs) return;
    g_lastScanUs = nowUs;
    float centers[1 + net::kMaxPeers][3]; int nc = 0;
    if (avatar::LocalPos(centers[nc])) ++nc;
    for (uint8_t p = 1; p < net::kMaxPeers; ++p) if (net::PeerLive(p) && avatar::PeerPos(p, centers[nc])) ++nc;
    if (!nc) return;
    const int n = sdk::ai::Scan(centers, nc, (float)Cfg().syncRadiusM, true, g_scan, kMax);
    g_scanN = n;
    h_scanned += n;
    for (uint8_t p = 1; p < net::kMaxPeers; ++p) {   // a new peer: announce every guard already in sync
        if (!net::PeerLive(p)) { g_announced[p] = false; continue; }
        if (g_announced[p]) continue;
        g_announced[p] = true;
        for (const HostGuard& h : g_host) {
            if (!h.used) continue;
            for (int i = 0; i < n; ++i) if (g_scan[i].objId == h.objId) { PostSpawned(p, h, g_scan[i].arch, g_scan[i].pos); break; }
        }
    }
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    size_t off = net::BeginState(w, net::HostNowUs());
    uint8_t cnt = 0;
    for (int i = 0; i < n; ++i) {
        const sdk::ai::Guard& g = g_scan[i];
        if (!g.objId) continue;
        HostGuard* h = HostFind(g.objId);
        if (!h) {
            for (HostGuard& s : g_host) if (!s.used) { h = &s; break; }
            if (!h) { ++h_full; continue; }
            *h = HostGuard{ true, g.objId, net::MakeNetId(0, ++g_counter), nowUs, g.ent, g.dead, 0, 0 };
            if (Cfg().guardKeyBind) h->keyFound = sdk::spawn::keys::Of(g.ent, &h->key, &h->keyKind);
            PostSpawned(net::kAllPeers, *h, g.arch, g.pos);
            ++h_spawned;
        } else if (Cfg().guardKeyBind && (!h->keyFound || h->ent != g.ent)) {   // the record arrived late, or a new body
            const bool was = h->keyFound; const uint64_t k0 = h->key;
            h->keyFound = sdk::spawn::keys::Of(g.ent, &h->key, &h->keyKind);
            if (h->keyFound && (!was || h->key != k0)) { PostSpawned(net::kAllPeers, *h, g.arch, g.pos); ++h_keyLate; }
        }
        h->lastSeenUs = nowUs;
        h->ent = g.ent; h->handle = sdk::entity::HandleOf(g.ent);
        if (g.dead && !h->dead) {   // host death -> every guest's copy dies (v1 PushHostDeath, 17/17)
            net::Event e; e.type = wire::kGuardKilled; e.netId = h->netId; e.len = 0;
            net::PostEvent(net::kAllPeers, e);
            ++h_killed;
        }
        h->dead = g.dead;
        net::Record r; r.netId = h->netId; Encode(g, r);
        if (!net::AddRecord(w, r)) {   // datagram full: send it, start the next
            net::EndCount(w, off, cnt); net::SendState(body, w.size());
            w = net::Writer(body, sizeof(body)); off = net::BeginState(w, net::HostNowUs()); cnt = 0;
            net::AddRecord(w, r);
        }
        ++cnt; ++h_sent;
    }
    if (cnt) { net::EndCount(w, off, cnt); net::SendState(body, w.size()); }
    for (HostGuard& h : g_host) {
        if (!h.used || nowUs - h.lastSeenUs < kUnseenUs) continue;
        net::Event e; e.type = wire::kGuardRemoved; e.netId = h.netId; e.len = 0;
        net::PostEvent(net::kAllPeers, e);
        h.used = false; ++h_removed;
    }
}

void OnDamage(const net::InEvent& e) {
    if (!net::IsHost()) return;
    CheckGen();
    HostGuard* h = nullptr;
    for (HostGuard& s : g_host) if (s.used && s.netId == e.ev.netId) { h = &s; break; }
    net::Reader rd(e.ev.data, e.ev.len);
    const uint32_t total = rd.U32(); (void)rd.U32();
    if (!h || !h->ent || !sdk::entity::StillIs(h->handle, h->ent) || !rd.ok()) { ++h_dmgUnresolved; return; }
    if (total <= h->dmgTotal) return;                                   // replayed or older: nothing new
    h->dmgTotal = total;
    const uint32_t svc = sdk::ai::HealthService(h->ent);
    const int cur = sdk::ai::Life(svc), maxL = sdk::ai::MaxLife(svc);
    if (!svc || cur < 0 || maxL < 1) { ++h_dmgDead; return; }          // already dead here
    const int target = (int)(((uint64_t)total * (uint32_t)maxL + 500) / 1000);   // 64-bit: total is off the wire
    const int dmg = target - h->dmgApplied;
    if (dmg <= 0) return;
    h->dmgApplied = target;
    if (cur - dmg <= 0) {
        sdk::ai::Kill(h->ent, true);                                // the scan sees it dead and tells every guest
        ++h_dmgKills;
        combat::GuestHit(h->ent, false);
        LOGI("[Guards] host kill id=%08X by guest damage (life %d, +%u permille)\n", h->netId, cur, total);
    } else {
        sdk::ai::SetLifeOwned(svc, cur - dmg);
        ++h_dmgApplied;
        combat::GuestHit(h->ent, true);
    }
}

// ---- guest ---------------------------------------------------------------------------------------------------------
struct Plan { std::atomic<uint32_t> seq{0}; HookMath::Transform m; uint32_t alias; uint16_t channel; int8_t layer; float ratio; uint8_t physics; uint8_t valid; };
struct Copy {
    // tick
    bool                used = false;
    uint32_t            netId = 0;
    uint64_t            objId = 0;
    uint16_t            arch = 0;
    float               spawnPos[3] = {};
    interp::Buffer      buf;
    Rx                  last{};
    bool                haveRx = false;
    void*               ent = nullptr;
    uint64_t            releaseAtUs = 0;     // releasing: free the slot at this time even if the body never updated
    float               target[3] = {};
    // shared with the body's own update
    std::atomic<void*>  human{nullptr};
    uint32_t            gen = 0;             // tick::WorldGen() at the bind (written before human is published)
    std::atomic<int>    release{0};          // 1 = the own update must release the body and then clear human
    Plan                plan;
    // the body's own update
    bool                taken = false;
    uint32_t            lastAlias = 0;
    float               actual[3] = {};
    uint32_t            applies = 0, aliasSet = 0, kept = 0, keptScored = 0;
    // phase 3b: 0 alive (driven), 1 kill requested, 2 dying (released, killed; latch after 8 own updates), 3 corpse
    std::atomic<int>    life{0};
    int                 dyingUpdates = 0;
    uint32_t            svc = 0;              // its health service (the life hook's key)
    uint32_t            dmgTotal = 0;         // permille sent to the host so far
    uint32_t            handle = 0;           // the bound body's own handle (engine/npc StillIs), tick-written at the bind
    std::atomic<int>    lost{0};              // its own update saw the body freed: the tick unbinds it
    // GuardKeyBind (tick)
    uint64_t            key = 0;              // the host body's spawn key (0 = none or not known)
    uint8_t             keyKind = 0xFF;       // spawnkey::Kind, 0xFF = the host sent none (not recorded there)
    uint8_t             boundBy = 0;          // 1 exact key, 3 key one cell away, 2 class + position
};
Copy     g_copy[kMax];
uint64_t g_lastBindUs = 0, g_lastStatsUs = 0, g_lastPoseLogUs = 0;
uint32_t c_binds = 0, c_bindFails = 0, c_releases = 0, c_decodeFail = 0, c_unknown = 0, c_killsRx = 0, c_killsOk = 0,
         c_killsFailed = 0, c_dmgTx = 0, c_lost = 0, c_wideBinds = 0, c_keyBinds = 0, c_keyNoLocal = 0, c_nearBinds = 0, c_posBindsKeyed = 0;
std::atomic<uint32_t> c_blocked{0}, c_postDropped{0};

// The life hook's table: bound live copies' health services -> NetId, double-buffered (the hook runs on any thread).
struct SvcMap { uint32_t svc[kMax]; uint32_t netId[kMax]; int n; };
DoubleBuf<SvcMap> g_svcMap;
void PublishSvcMap();
struct DamageCmd { uint32_t netId; uint32_t permille; };
void ApplyDamageCmd(const void* args);

Copy* CopyFind(uint32_t netId) { for (Copy& c : g_copy) if (c.used && c.netId == netId) return &c; return nullptr; }
bool  BodyTaken(void* ent) { for (Copy& c : g_copy) if (c.used && c.ent == ent) return true; return false; }

void StartRelease(Copy& c, uint64_t nowUs) {
    if (!c.ent) { c.used = false; return; }
    c.release.store(1, std::memory_order_release);
    c.releaseAtUs = nowUs + 2000000;
}

void OnSpawned(const net::InEvent& e) {
    if (net::IsHost() || e.peer != 0) return;
    Copy* c = CopyFind(e.ev.netId);
    if (!c) { for (Copy& s : g_copy) if (!s.used) { c = &s; break; } }
    if (!c) return;
    net::Reader rd(e.ev.data, e.ev.len);
    const uint64_t objId = rd.U64(); const uint16_t arch = rd.U16(); float pos[3]; for (float& f : pos) f = rd.F32();
    if (!rd.ok()) return;
    if (!c->used) { c->used = true; c->netId = e.ev.netId; c->ent = nullptr; c->haveRx = false; c->buf.Clear(); c->release.store(0); c->releaseAtUs = 0;
                    c->key = 0; c->keyKind = 0xFF; c->boundBy = 0; }
    c->objId = objId; c->arch = arch; memcpy(c->spawnPos, pos, sizeof(pos));
    if (rd.left() >= 9) { c->key = rd.U64(); c->keyKind = rd.U8(); if (!rd.ok()) { c->key = 0; c->keyKind = 0xFF; } }
}

void OnKilled(const net::InEvent& e) {
    if (net::IsHost() || e.peer != 0) return;
    Copy* c = CopyFind(e.ev.netId);
    ++c_killsRx;
    if (c && c->ent && c->life.load() == 0) c->life.store(1, std::memory_order_release);
    else if (c && !c->ent) c->life.store(3);   // never bound: it stays unbound as a corpse id
}

// Any thread (the SetLife hook): damage to a bound live copy is not applied here; it becomes a request to the host.
bool LifeFilter(uint32_t svc, int newLife) {
    uint32_t netId = 0;
    { DoubleBuf<SvcMap>::Reader m(g_svcMap); for (int i = 0; i < m->n; ++i) if (m->svc[i] == svc) { netId = m->netId[i]; break; } }
    if (!netId) return false;
    const int cur = sdk::ai::Life(svc), maxL = sdk::ai::MaxLife(svc);
    if (cur < 0 || maxL < 1 || newLife >= cur) return false;           // a corpse, not a health service, or a heal
    const int dmg = cur - (newLife < 0 ? -1 : newLife);                 // a kill asks for the whole remaining life
    uint32_t pm = (uint32_t)((dmg * 1000 + maxL / 2) / maxL); if (pm < 1) pm = 1;   // v1 OwnerDamageShouldBlock
    const DamageCmd cmd{ netId, pm };
    if (!tick::Post(&ApplyDamageCmd, &cmd, sizeof(cmd))) c_postDropped.fetch_add(1);
    c_blocked.fetch_add(1);
    return true;
}

void ApplyDamageCmd(const void* args) {   // the tick: accumulate and ask the host
    DamageCmd d; memcpy(&d, args, sizeof(d));
    Copy* c = CopyFind(d.netId);
    if (!c || c->life.load() != 0) return;   // already dying here: v1 skipped hits on corpses (combat-breadth fix)
    c->dmgTotal += d.permille;
    net::Event e; e.type = wire::kGuardDamage; e.netId = d.netId;
    net::Writer w(e.data, sizeof(e.data)); w.U32(c->dmgTotal); w.U32(d.permille); e.len = (uint8_t)w.size();
    net::PostEvent(0, e);
    ++c_dmgTx;
}

void PublishSvcMap() {
    SvcMap& m = g_svcMap.BeginWrite();
    m.n = 0;
    for (const Copy& c : g_copy)
        if (c.used && c.ent && c.svc && c.life.load() == 0 && !c.release.load() && m.n < kMax) { m.svc[m.n] = c.svc; m.netId[m.n] = c.netId; ++m.n; }
    g_svcMap.Publish();
}

void OnRemoved(const net::InEvent& e) {
    if (net::IsHost() || e.peer != 0) return;
    if (Copy* c = CopyFind(e.ev.netId)) StartRelease(*c, net::HostNowUs());
}

void OnGuard(const net::InRecord& r) {
    if (net::IsHost() || r.peer != 0) return; // review 2026-12-05 (F1): host authority; a relayed record carries its origin guest, never 0
    Copy* c = CopyFind(r.rec.netId);
    if (!c) { ++c_unknown; return; }
    Rx x;
    if (!Decode(r.rec, x)) { ++c_decodeFail; return; }
    c->last = x; c->haveRx = true;
    interp::Pose p; memcpy(p.pos, x.pos, sizeof(p.pos)); memcpy(p.quat, x.quat, sizeof(p.quat));
    c->buf.Push((int64_t)r.stampUs, p);
}

void Bind(uint64_t nowUs) {
    if (nowUs - g_lastBindUs < kBindEveryUs) return;
    g_lastBindUs = nowUs;
    static sdk::ai::Body bodies[256];
    const bool kb = Cfg().guardKeyBind != 0;
    // Pairing (identity = the host's NetId; coop-model.md R-own-1 after S-identity runs 3-4, Havana): the spawn key is the
    // best hint, not an id (BulkAI-style blob specs differ between copies). Pass 1: a keyed copy takes the local body of
    // its exact key, else of a key one cell away (a point on a cell edge). Pass 2, for every copy still unbound: the
    // nearest same-class body within 40 m whose key no copy claims (exactly or one cell away).
    for (int pass = kb ? 1 : 2; pass <= 2; ++pass)
    for (Copy& c : g_copy) {
        if (!c.used || c.ent || c.release.load() || !c.haveRx || c.last.dead || c.life.load() != 0) continue;
        if (pass == 1 && !c.key) continue;
        const int n = sdk::ai::Bodies(c.last.pos, pass == 1 ? kKeyBindM : kBindWideM, bodies, 256);
        int best = -1, bestTier = 9; float bestD = 1e30f;
        for (int i = 0; i < n; ++i) {
            if (BodyTaken(bodies[i].ent)) continue;
            uint64_t k = 0; uint8_t kind = 0;
            const bool rec = kb && sdk::spawn::keys::Of(bodies[i].ent, &k, &kind);
            int tier;
            if (pass == 1) {
                if (!rec || !k) continue;
                tier = k == c.key ? 1 : sdk::spawn::keys::Near(k, c.key) ? 3 : 9;
                if (tier == 9) continue;
            } else {
                if (bodies[i].arch != c.arch) continue;
                if (rec && k) {   // reserved: the body of another copy's key
                    bool claimed = false;
                    for (const Copy& o : g_copy)
                        if (&o != &c && o.used && o.key && !o.release.load() && (o.key == k || sdk::spawn::keys::Near(o.key, k))) { claimed = true; break; }
                    if (claimed) continue;
                }
                tier = 2;
            }
            const float dx = bodies[i].pos[0] - c.last.pos[0], dy = bodies[i].pos[1] - c.last.pos[1], dz = bodies[i].pos[2] - c.last.pos[2];
            const float d = dx * dx + dy * dy + dz * dz;
            if (tier < bestTier || (tier == bestTier && d < bestD)) { bestTier = tier; bestD = d; best = i; }
        }
        if (best < 0) { if (pass == 1) ++c_keyNoLocal; else ++c_bindFails; continue; }
        if (pass == 2 && bestD > kBindRadiusM * kBindRadiusM) ++c_wideBinds;
        c.boundBy = (uint8_t)bestTier;
        if (bestTier == 1) ++c_keyBinds; else if (bestTier == 3) ++c_nearBinds; else if (c.key) ++c_posBindsKeyed;
        const uint32_t hd = sdk::entity::HandleOf(bodies[best].ent);
        if (!hd) { ++c_bindFails; continue; }
        c.ent = bodies[best].ent; c.handle = hd; c.lost.store(0);
        c.taken = false; c.lastAlias = 0; c.applies = c.aliasSet = c.kept = c.keptScored = 0;
        c.svc = sdk::ai::HealthService(c.ent); c.life.store(0); c.dyingUpdates = 0;
        c.gen = tick::WorldGen();
        c.human.store(sdk::entity::HumanOf(c.ent), std::memory_order_release);
        sdk::coop::Adopt(c.human.load(std::memory_order_relaxed));   // [Coop] CoopClasses
        ++c_binds;
    }
}

void PublishPlans(uint64_t hostNow) {
    const int64_t T = (int64_t)hostNow - (int64_t)Cfg().guardDelayMs * 1000;
    for (Copy& c : g_copy) {
        if (!c.used || !c.ent || c.release.load() || c.life.load() != 0) continue;
        interp::Pose p;
        const interp::How how = c.buf.Sample(T, kExtrapUs, p);
        if (how == interp::How::Empty) continue;
        HookMath::Quaternion q; q.x = p.quat[0]; q.y = p.quat[1]; q.z = p.quat[2]; q.w = p.quat[3];
        HookMath::Transform m; HookMath::ToMatrix(&q, &m);
        m.M41 = p.pos[0]; m.M42 = p.pos[1]; m.M43 = p.pos[2]; m.M44 = 1.0f;
        const float dx = p.pos[0] - c.actual[0], dy = p.pos[1] - c.actual[1], dz = p.pos[2] - c.actual[2];
        const bool snap = !c.applies || dx * dx + dy * dy + dz * dz > kSnapM * kSnapM;
        memcpy(c.target, p.pos, sizeof(c.target));
        const uint32_t s = c.plan.seq.load(std::memory_order_relaxed);
        c.plan.seq.store(s + 1, std::memory_order_release);
        std::atomic_thread_fence(std::memory_order_release);
        c.plan.m = m; c.plan.alias = c.last.alias; c.plan.channel = c.last.channel; c.plan.layer = c.last.layer;
        c.plan.ratio = c.last.ratio; c.plan.physics = snap ? 1 : 0; c.plan.valid = 1;
        c.plan.seq.store(s + 2, std::memory_order_release);
    }
}

// A guard body's own Human update.
void OwnUpdate(void* human) {
    if (!human) return;
    for (Copy& c : g_copy) {
        if (c.human.load(std::memory_order_acquire) != human) continue;
        if (c.gen != tick::WorldGen()) return;   // bound before a reload: this address may be another body now
        if (!sdk::entity::StillIs(c.handle, c.ent)) {   // the engine freed the bound body (run 14): this is another one
            c.human.store(nullptr, std::memory_order_release);
            c.lost.store(1, std::memory_order_release);
            return;
        }
        if (c.release.load(std::memory_order_acquire)) {
            if (c.taken) sdk::ai::Release(c.ent);
            c.taken = false;
            sdk::coop::Release(human);   // alive (StillIs above): back to a plain Human
            c.human.store(nullptr, std::memory_order_release);
            c.release.store(2, std::memory_order_release);   // the tick frees the slot
            return;
        }
        const uint32_t s1 = c.plan.seq.load(std::memory_order_acquire);
        if (s1 & 1) return;
        HookMath::Transform m = c.plan.m;
        const uint32_t alias = c.plan.alias; const uint16_t channel = c.plan.channel; const int8_t layer = c.plan.layer;
        const float ratio = c.plan.ratio; const bool physics = c.plan.physics != 0; const bool valid = c.plan.valid != 0;
        std::atomic_thread_fence(std::memory_order_acquire);
        if (c.plan.seq.load(std::memory_order_relaxed) != s1 || !valid) return;
        const int life = c.life.load(std::memory_order_acquire);
        if (life == 1) {            // the host's kill: give the body back to the engine and kill it (v1 GuestKillMirrorEntity)
            if (c.taken) sdk::ai::Release(c.ent);
            c.taken = false;
            if (sdk::ai::Kill(c.ent, true)) ++c_killsOk; else ++c_killsFailed;
            c.dyingUpdates = 0;
            c.life.store(2, std::memory_order_release);
            return;
        }
        if (life == 2) {            // v1 corpse latch: after ~8 updates the AI is turned off again so it never re-poses the corpse
            if (++c.dyingUpdates >= 8) { sdk::ai::Take(c.ent); c.life.store(3, std::memory_order_release); }
            return;
        }
        if (life == 3) return;      // a corpse: nothing more to drive
        if (!c.taken) { if (!sdk::ai::Take(c.ent)) return; c.taken = true; }
        if (c.lastAlias) { ++c.keptScored; if (sdk::drive::CurrentAlias(human) == c.lastAlias) ++c.kept; }
        sdk::drive::Drive(c.ent, m, physics);
        float now[3];   // where the body really is after the write (the drive metric, not the commanded matrix)
        if (sdk::entity::Position(c.ent, now)) memcpy(c.actual, now, sizeof(now));
        if (alias && alias != c.lastAlias) { if (sdk::drive::PlayAlias(human, alias, channel, layer, ratio)) ++c.aliasSet; c.lastAlias = alias; }
        ++c.applies;
        return;
    }
}

void CheckGen() {
    const uint32_t gen = tick::WorldGen();
    if (gen == g_gen) return;
    const bool first = g_gen == 0;
    g_gen = gen;
    if (first) return;
    int n = 0;
    if (net::IsHost()) {
        for (HostGuard& h : g_host) if (h.used && h.ent) { h.ent = nullptr; ++n; }
    } else {
        for (Copy& c : g_copy) {
            if (!c.used) continue;
            if (c.ent) ++n;
            c.human.store(nullptr, std::memory_order_release);
            c.ent = nullptr; c.taken = false; c.svc = 0; c.dyingUpdates = 0;
            if (c.release.load()) { c.used = false; continue; }   // it was being released anyway
            const int life = c.life.load();
            if (life == 1 || life == 2) c.life.store(3);           // its body died here and is gone: a corpse id
        }
        g_svcMap.BeginWrite().n = 0; g_svcMap.Publish();   // no stale services for the life hook
    }
    ++g_reloads;
    LOGW("[Guards] the world was reloaded (gen %u): %d %s bodies dropped; %s\n", gen, n, net::IsHost() ? "host" : "copy",
         net::IsHost() ? "the next scan finds them again by objId" : "the copies bind again by position");
}

void GuestTick(uint64_t nowUs) {
    CheckGen();
    if (Cfg().guardKeyBind) sdk::spawn::keys::Drain();
    const uint64_t hostNow = net::HostNowUs();
    // A bound body the engine freed (Havana's population comes and goes; S-combat run 14 crashed driving one): unbind it
    // with no engine call, so Bind finds the copy a new body. Its own update also checks, for an address reused meanwhile.
    for (Copy& c : g_copy) {
        if (!c.used || !c.ent || (!c.lost.load(std::memory_order_acquire) && sdk::entity::StillIs(c.handle, c.ent))) continue;
        c.human.store(nullptr, std::memory_order_release);
        c.ent = nullptr; c.handle = 0; c.taken = false; c.svc = 0; c.dyingUpdates = 0; c.lost.store(0);
        ++c_lost;
        if (c.release.load()) { c.used = false; ++c_releases; continue; }
        const int life = c.life.load();
        if (life == 1 || life == 2) c.life.store(3);
    }
    if (!net::PeerLive(0)) {   // the host is gone: every body goes back to its AI
        for (Copy& c : g_copy) if (c.used && !c.release.load()) StartRelease(c, hostNow);
    } else {
        Bind(nowUs);
        PublishPlans(hostNow);
        PublishSvcMap();
    }
    for (Copy& c : g_copy) {
        if (!c.used || !c.release.load()) continue;
        if (c.release.load() == 2 || hostNow >= c.releaseAtUs) {
            if (c.release.load() != 2) c.human.store(nullptr);   // the body never updated: give up on it
            c.used = false; c.ent = nullptr; ++c_releases;
        }
    }
}

// S-identity inputs (tools/scenarios/S-identity.ps1), the guest every 5 s: the host's guards within 40 m of the guest's
// player by key class and how their copies are bound, and the guest's own fighters within 40 m that no copy holds (a guard
// that exists only here = a double, R-own-1).
void IdentityStats(bool haveMe, const float me[3]) {
    if (!haveMe) return;
    int near40 = 0, keyed40 = 0, keyBound40 = 0, keyWrong40 = 0, crew40 = 0, unknown40 = 0, posBound40 = 0, other40 = 0,
        nearBound40 = 0, bound40 = 0, unbound40 = 0;
    for (const Copy& c : g_copy) {
        if (!c.used || c.release.load() || !c.haveRx || c.last.dead) continue;
        const float dx = c.last.pos[0] - me[0], dy = c.last.pos[1] - me[1], dz = c.last.pos[2] - me[2];
        if (dx * dx + dy * dy + dz * dz > 1600.0f) continue;
        ++near40;
        if (c.ent) ++bound40; else ++unbound40;
        if (c.ent && c.boundBy == 3) ++nearBound40;
        if (c.key) {
            ++keyed40;
            if (c.ent && c.boundBy == 1) {
                uint64_t k = 0; uint8_t kind = 0;
                if (sdk::spawn::keys::Of(c.ent, &k, &kind) && k == c.key) ++keyBound40; else ++keyWrong40;
            }
        } else if (c.keyKind == sdk::spawn::keys::kOtherAnchor) ++crew40;
        else if (c.keyKind == 0xFF) ++unknown40;
        else ++other40;
        if (c.ent && c.boundBy == 2) ++posBound40;
    }
    static sdk::ai::Guard mine[kMax];
    const float centre[1][3] = { { me[0], me[1], me[2] } };
    const int n = sdk::ai::Scan(centre, 1, 40.0f, true, mine, kMax);
    int extra40 = 0, extraKeyed40 = 0, extraCrew40 = 0, localKeyed40 = 0;
    for (int i = 0; i < n; ++i) {
        if (mine[i].dead) continue;
        uint64_t k = 0; uint8_t kind = 0;
        const bool rec = sdk::spawn::keys::Of(mine[i].ent, &k, &kind);
        if (rec && k) ++localKeyed40;
        if (BodyTaken(mine[i].ent)) continue;
        ++extra40;
        if (rec && k) ++extraKeyed40; else if (rec && kind == sdk::spawn::keys::kOtherAnchor) ++extraCrew40;
    }
    // Diagnostics for an unmatched key (S-identity run 3, Havana: I1 54 %): every 15 s, up to 6 host keys near the guest with
    // no local body of that key, and up to 6 of the guest's own keyed fighters no copy holds, with where each is.
    static uint64_t s_lastKeyDiagUs = 0;
    const uint64_t nowUs = net::HostNowUs();
    if (nowUs - s_lastKeyDiagUs >= 15000000) {
        s_lastKeyDiagUs = nowUs;
        int shown = 0;
        for (const Copy& c : g_copy) {
            if (shown >= 6 || !c.used || c.release.load() || !c.haveRx || c.last.dead || !c.key || c.ent) continue;
            const float dx = c.last.pos[0] - me[0], dy = c.last.pos[1] - me[1], dz = c.last.pos[2] - me[2];
            if (dx * dx + dy * dy + dz * dz > 1600.0f) continue;
            LOGI("[KeyDiag] host key %016llX unmatched here, host body at (%.1f, %.1f, %.1f)\n", (unsigned long long)c.key, c.last.pos[0],
                 c.last.pos[1], c.last.pos[2]);
            ++shown;
        }
        shown = 0;
        for (int i = 0; i < n && shown < 6; ++i) {
            uint64_t kk = 0; uint8_t kind = 0; uint32_t seq = 0;
            if (mine[i].dead || BodyTaken(mine[i].ent) || !sdk::spawn::keys::Of(mine[i].ent, &kk, &kind, &seq) || !kk) continue;
            LOGI("[KeyDiag] local key %016llX (seq %u) unbound, body at (%.1f, %.1f, %.1f)\n", (unsigned long long)kk, seq, mine[i].pos[0],
                 mine[i].pos[1], mine[i].pos[2]);
            ++shown;
        }
    }
    const sdk::spawn::keys::Stats k = sdk::spawn::keys::Get();
    LOGI("[Stats] identity guest near40=%d keyed40=%d keyBound40=%d keyWrong40=%d crew40=%d unknown40=%d otherKind40=%d "
         "posBound40=%d nearBound40=%d bound40=%d unbound40=%d localFighters40=%d localKeyed40=%d extra40=%d extraKeyed40=%d "
         "extraCrew40=%d keyBinds=%u nearBinds=%u posBindsKeyed=%u keyNoLocal=%u | spawnkey req=%u reqKeyed=%u built=%u "
         "builtNoReq=%u table=%u\n", near40, keyed40, keyBound40, keyWrong40, crew40, unknown40, other40, posBound40, nearBound40,
         bound40, unbound40, n, localKeyed40, extra40, extraKeyed40, extraCrew40, c_keyBinds, c_nearBinds, c_posBindsKeyed, c_keyNoLocal,
         k.req, k.reqKeyed, k.built, k.builtNoReq, k.table);
}

void LogStats(uint64_t nowUs) {
    if (nowUs - g_lastStatsUs < 5000000) return;
    g_lastStatsUs = nowUs;
    if (net::IsHost()) {
        int live = 0, keyed = 0, crew = 0, other = 0, norec = 0;
        for (const HostGuard& h : g_host) {
            if (!h.used) continue;
            ++live;
            if (!h.keyFound) ++norec; else if (h.key) ++keyed; else if (h.keyKind == sdk::spawn::keys::kOtherAnchor) ++crew; else ++other;
        }
        int shared = 0;   // keyed live guards whose key another live guard also has (one spawner, several bodies)
        for (int i = 0; i < kMax; ++i) {
            if (!g_host[i].used || !g_host[i].key) continue;
            for (int j = 0; j < kMax; ++j) if (j != i && g_host[j].used && g_host[j].key == g_host[i].key) { ++shared; break; }
        }
        LOGI("[Stats] guards host live=%d scanned=%u sent=%u spawned=%u removed=%u full=%u killed=%u dmgApplied=%u dmgKills=%u "
             "dmgUnresolved=%u dmgDead=%u reloads=%u\n", live, h_scanned, h_sent, h_spawned, h_removed, h_full, h_killed, h_dmgApplied,
             h_dmgKills, h_dmgUnresolved, h_dmgDead, g_reloads);
        if (Cfg().guardKeyBind) {
            const sdk::spawn::keys::Stats k = sdk::spawn::keys::Get();
            LOGI("[Stats] guardkeys host live=%d keyed=%d shared=%d crew=%d otherKind=%d noRecord=%d keyLate=%u | spawnkey fac=%u req=%u "
                 "reqKeyed=%u reqOther=%u built=%u builtNoReq=%u table=%u overwrites=%u clears=%u cls=%u/%u/%u/%u/%u/%u kind=%u/%u/%u/%u/%u\n",
                 live, keyed, shared, crew, other, norec, h_keyLate, k.fac, k.req, k.reqKeyed, k.reqOther, k.built, k.builtNoReq, k.table,
                 k.overwrites, k.clears, k.cls[0], k.cls[1], k.cls[2], k.cls[3], k.cls[4], k.cls[5], k.kind[0], k.kind[1], k.kind[2],
                 k.kind[3], k.kind[4]);
        }
        h_scanned = h_sent = 0;
        return;
    }
    float me[3]; const bool haveMe = avatar::LocalPos(me);
    int known = 0, bound = 0, near40 = 0, bound40 = 0; uint32_t applies = 0, aliasSet = 0, kept = 0, ks = 0;
    for (Copy& c : g_copy) {
        if (!c.used || c.release.load()) continue;
        ++known; if (c.ent) ++bound;
        if (haveMe && c.haveRx) {
            const float dx = c.last.pos[0] - me[0], dy = c.last.pos[1] - me[1], dz = c.last.pos[2] - me[2];
            if (dx * dx + dy * dy + dz * dz <= 1600.0f) { ++near40; if (c.ent) ++bound40; }
        }
        applies += c.applies; aliasSet += c.aliasSet; kept += c.kept; ks += c.keptScored;
        c.applies = c.aliasSet = c.kept = c.keptScored = 0;
    }
    if (Cfg().guardKeyBind) IdentityStats(haveMe, me);
    LOGI("[Stats] guards guest known=%d bound=%d near40=%d bound40=%d binds=%u bindFails=%u releases=%u applies=%u "
         "aliasSet=%u kept=%u/%u (%.1f%%) unknown=%u decodeFail=%u killsRx=%u killsOk=%u killsFailed=%u blocked=%u dmgTx=%u "
         "postDropped=%u reloads=%u lost=%u wideBinds=%u\n", known, bound, near40, bound40, c_binds, c_bindFails, c_releases, applies, aliasSet, kept, ks,
         ks ? 100.0 * kept / ks : 0.0, c_unknown, c_decodeFail, c_killsRx, c_killsOk, c_killsFailed, c_blocked.load(), c_dmgTx,
         c_postDropped.load(), g_reloads, c_lost, c_wideBinds);
    c_bindFails = 0;
}

void PoseLog(uint64_t nowUs) {   // S-guards inputs (tools/guard_metrics.py): 5 Hz, host time
    if (nowUs - g_lastPoseLogUs < 200000 || net::LivePeers() == 0) return;
    g_lastPoseLogUs = nowUs;
    const unsigned long long t = (unsigned long long)net::HostNowUs();
    if (net::IsHost()) {
        int shown = 0;
        for (int i = 0; i < kMax && shown < 16; ++i) {
            const HostGuard& h = g_host[i];
            if (!h.used) continue;
            for (int k = 0; k < g_scanN; ++k) if (g_scan[k].ent && g_scan[k].objId == h.objId) {
                LOGI("[GPose] host id=%08X t=%llu pos=%.3f,%.3f,%.3f alias=%08X\n", h.netId, t, g_scan[k].pos[0], g_scan[k].pos[1],
                     g_scan[k].pos[2], g_scan[k].alias);
                ++shown; break;
            }
        }
        return;
    }
    for (const Copy& c : g_copy)
        if (c.used && c.ent && c.applies)
            LOGI("[GPose] copy id=%08X t=%llu target=%.3f,%.3f,%.3f actual=%.3f,%.3f,%.3f\n", c.netId, t, c.target[0], c.target[1],
                 c.target[2], c.actual[0], c.actual[1], c.actual[2]);
}

void Tick(void*, uint64_t nowUs) {
    if (net::LivePeers() == 0 && net::IsHost()) return;
    if (net::IsHost()) HostTick(nowUs); else GuestTick(nowUs);
    PoseLog(nowUs);
    LogStats(nowUs);
}

}  // namespace

uint32_t NetIdOfBody(void* ent) {
    if (!ent) return 0;
    CheckGen();
    if (net::IsHost()) { for (const HostGuard& h : g_host) if (h.used && h.ent == ent) return h.netId; return 0; }
    for (const Copy& c : g_copy) if (c.used && c.ent == ent && !c.release.load()) return c.netId;
    return 0;
}

void* HostBody(uint32_t netId) {
    if (!net::IsHost() || !netId) return nullptr;
    CheckGen();
    for (const HostGuard& h : g_host)
        if (h.used && h.netId == netId) return h.dead || !sdk::entity::StillIs(h.handle, h.ent) ? nullptr : h.ent;
    return nullptr;
}

void DescribeHost(uint32_t netId, char* out, unsigned outLen) {
    if (!out || !outLen) return;
    for (const HostGuard& h : g_host) {
        if (!h.used || h.netId != netId) continue;
        const uint32_t now = sdk::entity::HandleOf(h.ent);
        const void* obj = h.handle ? mem::HandleObject((const void*)(uintptr_t)h.handle) : nullptr;
        uint32_t w2 = 0; if (h.handle) mem::Read((uintptr_t)h.handle + 8, &w2);
        snprintf(out, outLen, "ent %p handle %08X handle now %08X (+8 %08X) decodes to %p dead %u seen %llu ms ago", h.ent,
                 h.handle, now, w2, obj, h.dead, (unsigned long long)((clock::NowUs() - h.lastSeenUs) / 1000));
        return;
    }
    snprintf(out, outLen, "unknown id");
}

void Init() {
    if (Cfg().guards != 1) { LOGI("[Guards] host-owned guards off ([Coop] Guards=%d; 2 = sync/owned)\n", Cfg().guards); return; }
    net::OnRecordKind(wire::kGuard, &OnGuard);
    net::OnEventType(wire::kGuardSpawned, &OnSpawned);
    net::OnEventType(wire::kGuardRemoved, &OnRemoved);
    net::OnEventType(wire::kGuardKilled, &OnKilled);
    net::OnEventType(wire::kGuardDamage, &OnDamage);
    if (!sdk::ai::InstallLifeHook(&LifeFilter)) LOGE("[Guards] SetLife hook refused: guest hits on copies stay local\n");
    tick::Register("guards", 250, &Tick);
    tick::RegisterOwnUpdate("guards-copy", &OwnUpdate);
    if (Cfg().guardKeyBind && !sdk::spawn::keys::Install()) LOGE("[Guards] spawn-key hooks refused: copies bind by position only\n");
    LOGI("[Guards] on (SyncRadiusM %d, GuardDelayMs %d, GuardKeyBind %d%s)\n", Cfg().syncRadiusM, Cfg().guardDelayMs, Cfg().guardKeyBind,
         Cfg().guardKeyBind && !sdk::spawn::keys::Installed() ? ", hooks refused" : "");
}

}  // namespace v2::guards

// sync/forts (forts.h).
#include "forts.h"
#include "kinds.h"
#include "peership.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../sdk/naval.h"
#include "../sdk/world.h"
#include "../net/net.h"

#include <cmath>
#include <cstring>

namespace v2::forts {
namespace {

constexpr uint64_t kStatsUs = 5000000;
constexpr uint64_t kRetryUs = 1000000, kRetryForUs = 30000000;   // a hit on a tower not loaded here: every 1 s for 30 s
struct In { uint8_t peer; sdk::naval::fort::TowerHit h; uint64_t firstUs, nextUs; };
In       g_in[32]; int g_inN = 0;   // received hits not replayed yet (game tick only: net::TickDrain dispatches OnHit)
uint32_t s_tx = 0, s_txFail = 0, s_rx = 0, s_rxDrop = 0, s_replayed = 0, s_replayFail = 0, s_noGhost = 0, s_test = 0;
uint64_t g_lastStatsUs = 0, g_testUs = 0, g_nearSinceUs = 0, g_coreWaitUs = 0;
constexpr float kCoreMax = 100000.0f;   // a "core" tower (S-forts run 3: max 1,000,000, not in the HUD's "x/7" count)

// [Coop] FortCapture: a partner's capture waits 10 s for this copy's own data chain, then (still hostile here) is set
// through the same writer; a fort not found within 1 km of its position is retried every 2 s for 60 s
constexpr uint64_t kCapGraceUs = 10000000, kCapRetryUs = 2000000, kCapForUs = 60000000;
struct CapIn { uint8_t peer; float pos[3]; uint32_t ptype, pcount; uint8_t action; uint64_t firstUs, nextUs; };
CapIn    g_cap[8]; int g_capN = 0;
// a partner's capture whose fort had no manager here within kCapForUs (live 2026-12-06, the owner's save: a fort whose
// defences are down has no FortTowerManager in the world until its land capture): kept for the session and applied when a
// census here sees that fort hostile
struct CapKeep { float pos[3]; uint32_t ptype; uint8_t peer; };
CapKeep  g_capKeep[8]; int g_capKeepN = 0;
uint32_t s_capLate = 0;
uint32_t s_capTx = 0, s_capRx = 0, s_capOwn = 0, s_capApplied = 0, s_capFail = 0, s_actions = 0;

// The forts the census found, watched every tick (S-forts run 4: once the 7 normal towers fell, both copies' census
// lost the fort's manager and all 8 towers within ~6 s, the 5 s census never saw FortIsDestroyed): FortIsDestroyed
// (+0x83) 0 -> 1, and the manager leaving the world (its vtable 0x02722048 gone), each logged once with our distance.
// A fort seen hostile and later friendly (by position, any manager) is our capture too (FortCapture).
struct Track { float pos[3]; void* mgr; uint8_t destroyed, gone, everHostile, captureSent, seen; };
Track g_track[8]; int g_trackN = 0;
struct IconSeen { void* icon; uint32_t settings, flags, key; uint8_t here; };
IconSeen g_iconSeen[16]; int g_iconSeenN = 0;

// the fort icons within 3 km of `at`: logged every census (the fields a capture may change), and at once on a change
void IconTick(const float at[3], bool census) {
    sdk::naval::fort::StartIconScan();
    sdk::naval::fort::Icon ic[16];
    const int n = sdk::naval::fort::Icons(ic, 16);
    for (int i = 0; i < n; ++i) {
        const float dx = ic[i].pos[0] - at[0], dy = ic[i].pos[1] - at[1];
        if (dx * dx + dy * dy > 9000000.0f) continue;
        IconSeen* seen = nullptr;
        for (int k = 0; k < g_iconSeenN; ++k) if (g_iconSeen[k].icon == ic[i].icon) seen = &g_iconSeen[k];
        const bool changed = seen && (seen->settings != ic[i].settings || seen->flags != ic[i].flags || seen->key != ic[i].key || seen->here != ic[i].here);
        if (census || changed || !seen)
            LOGI("[Fort] icon %p at %.1f %.1f %.1f settings %08X flags %08X key %08X playerAt %u%s host %llu us\n", ic[i].icon, ic[i].pos[0], ic[i].pos[1],
                 ic[i].pos[2], ic[i].settings, ic[i].flags, ic[i].key, ic[i].here, changed ? " CHANGED" : "", (unsigned long long)net::HostNowUs());
        if (!seen && g_iconSeenN < 16) seen = &g_iconSeen[g_iconSeenN++];
        if (seen) *seen = IconSeen{ ic[i].icon, ic[i].settings, ic[i].flags, ic[i].key, ic[i].here };
    }
}

Track* TrackAt(const float p[3]) {
    for (int i = 0; i < g_trackN; ++i) {
        const float dx = g_track[i].pos[0] - p[0], dy = g_track[i].pos[1] - p[1];
        if (dx * dx + dy * dy <= 2500.0f) return &g_track[i];
    }
    // review 2026-12-05 (S10): a full table reuses a fort no longer in the world (its manager gone), else the next slot in
    // turn, so the 9th fort of a session is still tracked
    static int s_next = 0;
    int slot = g_trackN < 8 ? g_trackN++ : -1;
    for (int i = 0; slot < 0 && i < 8; ++i) if (!g_track[i].mgr || g_track[i].gone) slot = i;
    if (slot < 0) { slot = s_next; s_next = (s_next + 1) % 8; }
    Track& t = g_track[slot];
    t = Track{};
    memcpy(t.pos, p, sizeof(t.pos));
    return &t;
}

float DistTo(const float p[3], void* mine) {
    float q[3], r[4];
    if (mine && sdk::naval::ship::Pose(mine, q, r)) return sqrtf((q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]));
    HookMath::Transform pm;
    void* pl = sdk::world::LocalPlayerEntity();
    if (pl && sdk::naval::ship::EntityMatrix(pl, &pm)) return sqrtf((pm.M41 - p[0]) * (pm.M41 - p[0]) + (pm.M42 - p[1]) * (pm.M42 - p[1]));
    return -1.0f;
}

void WatchTick(void* mine) {
    static uint32_t s_gen = 0;   // S10: a reload freed every manager; positions and the capture marks stay
    if (s_gen != tick::WorldGen()) { s_gen = tick::WorldGen(); for (int i = 0; i < g_trackN; ++i) { g_track[i].mgr = nullptr; g_track[i].gone = 0; } }
    for (int i = 0; i < g_trackN; ++i) {
        Track& t = g_track[i];
        if (!t.mgr || t.gone) continue;
        if (mem::Vtable(t.mgr) != 0x02722048u) {
            t.gone = 1;
            LOGI("[Fort] fort %p at %.1f %.1f %.1f left the world (its manager is gone) dist %.0f host %llu us\n", t.mgr, t.pos[0], t.pos[1], t.pos[2],
                 DistTo(t.pos, mine), (unsigned long long)net::HostNowUs());
            t.mgr = nullptr;
            continue;
        }
        const uint8_t d = mem::ReadOr<uint8_t>((uintptr_t)t.mgr + 0x83, 0);
        if (d && !t.destroyed)
            LOGI("[Fort] fort %p at %.1f %.1f %.1f destroyed (FortIsDestroyed 1) dist %.0f host %llu us\n", t.mgr, t.pos[0], t.pos[1], t.pos[2],
                 DistTo(t.pos, mine), (unsigned long long)net::HostNowUs());
        t.destroyed = d;
    }
}

// [Coop] FortTowers (docs/v2/re/fort-state.md recipe 1-2; the owner: "same fort states"): the host is the authority on
// which towers are down. Once a second it checks the towers it knows (sdk::naval::fort::KnownTowers); a tower that is down
// (sdk::naval::fort::Down) is sent as kFortDown, at once and again every 15 s (a guest arriving later, a tower not loaded
// there yet). A guest given a tower down that is not down here posts the engine's own kill (kind 4, as DestroyAllTowers);
// a tower not found here is retried every 1 s for 30 s. Each tower is killed at most once per world gen here.
constexpr uint64_t kDownResendUs = 15000000;
struct DownTx { float pos[3]; uint64_t lastUs; };
DownTx g_downTx[64]; int g_downTxN = 0;
struct DownIn { float pos[3]; uint64_t firstUs, nextUs; };
DownIn g_downIn[32]; int g_downInN = 0;
struct DownDone { float pos[3]; uint32_t gen; };
DownDone g_downDone[64]; int g_downDoneN = 0;
uint64_t g_downScanUs = 0;
uint32_t s_downTx = 0, s_downRx = 0, s_downKill = 0, s_downAlready = 0, s_downMissing = 0, s_downKillFail = 0;
bool Near4(const float a[3], const float b[3]) { const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2]; return dx * dx + dy * dy + dz * dz <= 16.0f; }

void SendDown(const float p[3]) {
    net::Event e; e.type = wire::kFortDown; e.netId = 0;
    net::Writer w(e.data, sizeof(e.data));
    for (int k = 0; k < 3; ++k) w.F32(p[k]);
    e.len = (uint8_t)w.size();
    if (net::PostEvent(net::kAllPeers, e)) ++s_downTx;
}

void HostDownTick(uint64_t nowUs) {
    if (nowUs - g_downScanUs < 1000000) return;
    g_downScanUs = nowUs;
    void* t[64];
    const int n = sdk::naval::fort::KnownTowers(t, 64);
    for (int i = 0; i < n; ++i) {
        void* ent = sdk::naval::fort::TowerEntity(t[i]);
        HookMath::Transform m;
        if (!ent || !sdk::naval::ship::EntityMatrix(ent, &m) || !sdk::naval::fort::Down(t[i])) continue;
        const float p[3] = { m.M41, m.M42, m.M43 };
        DownTx* d = nullptr;
        for (int k = 0; k < g_downTxN; ++k) if (Near4(g_downTx[k].pos, p)) { d = &g_downTx[k]; break; }
        if (!d) {
            if (g_downTxN >= 64) continue;
            d = &g_downTx[g_downTxN++]; memcpy(d->pos, p, sizeof(d->pos)); d->lastUs = 0;
            LOGI("[Fort] tower at %.1f %.1f %.1f is down here: sent host %llu us\n", p[0], p[1], p[2], (unsigned long long)net::HostNowUs());
        }
        if (!d->lastUs || nowUs - d->lastUs >= kDownResendUs) { d->lastUs = nowUs; SendDown(d->pos); }
    }
}

void OnDown(const net::InEvent& in) {
    if (in.ev.type != wire::kFortDown || !Cfg().fortTowers || net::IsHost() || in.peer != 0) return;
    net::Reader r(in.ev.data, in.ev.len);
    DownIn x{};
    for (float& f : x.pos) f = r.F32();
    if (!r.ok()) return;
    ++s_downRx;
    for (int k = 0; k < g_downDoneN; ++k) if (g_downDone[k].gen == tick::WorldGen() && Near4(g_downDone[k].pos, x.pos)) return;
    for (int k = 0; k < g_downInN; ++k) if (Near4(g_downIn[k].pos, x.pos)) return;
    if (g_downInN < 32) g_downIn[g_downInN++] = x;
}

void GuestDownTick(uint64_t nowUs) {
    int keep = 0;
    for (int i = 0; i < g_downInN; ++i) {
        DownIn x = g_downIn[i];
        if (!x.firstUs) x.firstUs = nowUs;
        if (nowUs < x.nextUs) { g_downIn[keep++] = x; continue; }
        void* tw = sdk::naval::fort::TowerAt(x.pos);
        if (!tw) {
            if (nowUs - x.firstUs < kRetryForUs) { x.nextUs = nowUs + kRetryUs; g_downIn[keep++] = x; }
            else ++s_downMissing;
            continue;
        }
        const bool already = sdk::naval::fort::Down(tw);
        float mx = -1.0f; const float h = sdk::naval::fort::Health(tw, &mx);
        bool ok = true;
        if (already) ++s_downAlready;
        else { ok = sdk::naval::fort::PostKill(sdk::naval::fort::TowerEntity(tw)); if (ok) ++s_downKill; else ++s_downKillFail; }
        LOGI("[Fort] host tower down at %.1f %.1f %.1f: here health %.2f/%.2f %s host %llu us\n", x.pos[0], x.pos[1], x.pos[2], h, mx,
             already ? "already down" : (ok ? "kill posted" : "kill FAILED"), (unsigned long long)net::HostNowUs());
        DownDone& d = g_downDone[g_downDoneN < 64 ? g_downDoneN++ : (int)(s_downRx % 64)];
        memcpy(d.pos, x.pos, sizeof(d.pos)); d.gen = tick::WorldGen();
    }
    g_downInN = keep;
}

void Write(net::Writer& w, const sdk::naval::fort::TowerHit& h) {
    for (float f : h.towerPos) w.F32(f);
    for (float f : h.pos) w.F32(f);
    for (float f : h.dir) w.F32(f);
    w.F32(h.damage); w.U8((uint8_t)h.ammo); w.U8(h.flag); w.U32(h.volley);
}

void OnHit(const net::InEvent& in) {
    if (in.ev.type != wire::kFortHit || !Cfg().forts) return;
    net::Reader r(in.ev.data, in.ev.len);
    In x{}; x.peer = in.peer;
    for (float& f : x.h.towerPos) f = r.F32();
    for (float& f : x.h.pos) f = r.F32();
    for (float& f : x.h.dir) f = r.F32();
    x.h.damage = r.F32(); x.h.ammo = r.U8(); x.h.flag = r.U8(); x.h.volley = r.U32();
    if (!r.ok()) return;
    ++s_rx;
    if (g_inN < 32) g_in[g_inN++] = x; else ++s_rxDrop;
}

void OnCapture(const net::InEvent& in) {
    if (in.ev.type != wire::kFortCapture || !Cfg().fortCapture) return;
    net::Reader r(in.ev.data, in.ev.len);
    CapIn x{}; x.peer = in.peer;
    for (float& f : x.pos) f = r.F32();
    x.ptype = r.U32(); x.pcount = r.U16(); x.action = r.U8();
    if (!r.ok()) return;
    ++s_capRx;
    LOGI("[Fort] capture from peer %u: fort at %.1f %.1f %.1f target type %u factions %u host %llu us\n", x.peer, x.pos[0], x.pos[1], x.pos[2],
         x.ptype, x.pcount, (unsigned long long)net::HostNowUs());
    if (g_capN < 8) g_cap[g_capN++] = x;
}

void SendCapture(const sdk::naval::fort::ActionRec& a) {
    net::Event e; e.type = wire::kFortCapture; e.netId = 0;
    net::Writer w(e.data, sizeof(e.data));
    for (float f : a.pos) w.F32(f);
    w.U32(a.ptype); w.U16((uint16_t)a.pcount); w.U8((uint8_t)a.action);
    e.len = (uint8_t)w.size();
    const bool ok = net::PostEvent(net::kAllPeers, e);
    if (ok) ++s_capTx;
    LOGI("[Fort] capture sent: fort at %.1f %.1f %.1f target type %u factions %u ok %d host %llu us\n", a.pos[0], a.pos[1], a.pos[2], a.ptype, a.pcount,
         ok ? 1 : 0, (unsigned long long)net::HostNowUs());
}

void CaptureTick(uint64_t nowUs) {
    sdk::naval::fort::ActionRec a{};
    while (sdk::naval::fort::TakeAction(&a)) {
        ++s_actions;
        LOGI("[Fort] action %u on fort %p at %.1f %.1f %.1f applyAll %u target type %u factions %u friendly %u -> %u host %llu us\n", a.action, a.mgr,
             a.pos[0], a.pos[1], a.pos[2], a.applyAll, a.ptype, a.pcount, a.before, a.after, (unsigned long long)net::HostNowUs());
        if (a.before == 0 && a.after == 1) {   // this copy's fort just turned friendly: its capture
            Track* t = TrackAt(a.pos);
            if (!t || !t->captureSent) { if (t) t->captureSent = 1; SendCapture(a); }
        }
    }
    int keep = 0;
    for (int i = 0; i < g_capN; ++i) {
        CapIn x = g_cap[i];
        if (!x.firstUs) x.firstUs = nowUs;
        if (nowUs - x.firstUs < kCapGraceUs || nowUs < x.nextUs) { g_cap[keep++] = x; continue; }
        float at[3] = {};
        void* mgr = sdk::naval::fort::ManagerAt(x.pos, 1000.0f, at);
        if (!mgr && nowUs - x.firstUs < kCapForUs) { x.nextUs = nowUs + kCapRetryUs; g_cap[keep++] = x; continue; }
        if (!mgr) {
            int k = 0;
            while (k < g_capKeepN && (fabsf(g_capKeep[k].pos[0] - x.pos[0]) > 50.0f || fabsf(g_capKeep[k].pos[1] - x.pos[1]) > 50.0f)) ++k;
            if (k == g_capKeepN && g_capKeepN < 8) ++g_capKeepN;
            if (k < 8) g_capKeep[k] = CapKeep{ { x.pos[0], x.pos[1], x.pos[2] }, x.ptype, x.peer };
        }
        const int before = sdk::naval::fort::Friendly(mgr);
        bool ok = before == 1;
        const char* what = "already friendly here (own chain)";
        if (mgr && before == 0) {
            const uint32_t type = x.ptype == 2 ? 1u : x.ptype;   // a Faction target becomes None (the factions are not sent)
            ok = sdk::naval::fort::ApplyTargetType(mgr, type) && sdk::naval::fort::Friendly(mgr) == 1;
            what = ok ? "applied" : "apply failed";
            if (ok) ++s_capApplied; else ++s_capFail;
        } else if (before == 1) ++s_capOwn;
        else { ++s_capFail; what = "no fort here (kept: applied when it shows hostile here)"; }
        LOGI("[Fort] capture from peer %u: fort at %.1f %.1f %.1f (here %.1f %.1f) %s friendly %d -> %d after %u ms host %llu us\n", x.peer, x.pos[0],
             x.pos[1], x.pos[2], at[0], at[1], what, before, sdk::naval::fort::Friendly(mgr), (unsigned)((nowUs - x.firstUs) / 1000),
             (unsigned long long)net::HostNowUs());
    }
    g_capN = keep;
}

void Send(const sdk::naval::fort::TowerHit& h, const char* what) {
    net::Event e; e.type = wire::kFortHit; e.netId = 0;
    net::Writer w(e.data, sizeof(e.data));
    Write(w, h);
    e.len = (uint8_t)w.size();
    const bool ok = net::PostEvent(net::kAllPeers, e);
    if (ok) ++s_tx; else ++s_txFail;
    LOGI("[Fort] %s: tower at %.1f %.1f %.1f damage %.2f ammo %u volley %08X ok %d host %llu us\n", what, h.towerPos[0], h.towerPos[1], h.towerPos[2],
         h.damage, h.ammo, h.volley, ok ? 1 : 0, (unsigned long long)net::HostNowUs());
}

void Tick(void*, uint64_t nowUs) {
    void* mine = sdk::naval::ship::PlayerShip();
    sdk::naval::fort::SetSelf(mine);
    if (Cfg().fortCapture) CaptureTick(nowUs);
    if (Cfg().fortTowers) { if (net::IsHost()) HostDownTick(nowUs); else GuestDownTick(nowUs); }
    WatchTick(mine);
    sdk::naval::fort::TowerHit h{};
    while (sdk::naval::fort::TakeHit(&h)) Send(h, "hit sent");
    int keep = 0;
    for (int i = 0; i < g_inN; ++i) {
        In x = g_in[i];
        if (!x.firstUs) x.firstUs = nowUs;
        if (nowUs < x.nextUs) { g_in[keep++] = x; continue; }
        // our ghost of the shooter's Jackdaw is the attacker; without one (beyond its range) the hit lands without an
        // attacker, so the tower still takes it
        void* attacker = peership::GhostEntity(x.peer);
        float before = -1.0f;
        const bool ok = sdk::naval::fort::Replay(x.h, attacker, &before);
        if (!ok && nowUs - x.firstUs < kRetryForUs) { x.nextUs = nowUs + kRetryUs; g_in[keep++] = x; continue; }   // its tower is not here (yet)
        if (ok) ++s_replayed; else ++s_replayFail;
        if (!attacker) ++s_noGhost;
        LOGI("[Fort] hit replayed from peer %u: tower at %.1f %.1f %.1f damage %.2f volley %08X attacker %s waited %u ms ok %d health before %.2f host %llu us\n",
             x.peer, x.h.towerPos[0], x.h.towerPos[1], x.h.towerPos[2], x.h.damage, x.h.volley, attacker ? "ghost" : "none",
             (unsigned)((nowUs - x.firstUs) / 1000), ok ? 1 : 0, before, (unsigned long long)net::HostNowUs());
    }
    g_inN = keep;
#ifdef AC4COOP_DEVTOOLS
    // [Dev] FortTestHitSec: the host posts a DamageTower hit (10 % of max) by its own Jackdaw on the live tower with the
    // lowest max within 1 km, every N s, from 30 s after its census first saw towers (the partner's ship arrives within
    // that; S-forts run 2: a gate on the partner's ghost never opened, the ghost being rebuilt 74 times at 46 m): the
    // detour captures it as ours and the partner must replay it (S-forts)
    void* known[1];
    const bool towersHere = sdk::naval::fort::KnownTowers(known, 1) > 0;
    g_nearSinceUs = towersHere ? (g_nearSinceUs ? g_nearSinceUs : nowUs) : 0;
    if (const int sec = Cfg().devFortTestHitSec; sec > 0 && net::IsHost() && mine && net::LivePeers() > 0 && g_nearSinceUs && nowUs - g_nearSinceUs >= 30000000) {
        if (!g_testUs) g_testUs = nowUs;
        if (nowUs - g_testUs >= (uint64_t)sec * 1000000) {
            g_testUs = nowUs;
            void* towers[sdk::naval::fort::kKnownTowers]; const int n = sdk::naval::fort::KnownTowers(towers, sdk::naval::fort::kKnownTowers);
            float mp[3], mq[4];
            int best = -1; float bestMax = 0.0f, bestHp = 0.0f; HookMath::Transform bestM{};
            for (int k = 0; k < n && sdk::naval::ship::Pose(mine, mp, mq); ++k) {   // the live tower with the lowest max within 1 km
                void* te = sdk::naval::fort::TowerEntity(towers[k]);
                float mx = -1.0f, mn = -1.0f; const float hp = sdk::naval::fort::Health(towers[k], &mx, &mn);
                if (!te || mx <= 0.0f || hp <= mn + 0.001f || sdk::naval::fort::Disabled(towers[k])) continue;   // a disabled tower takes no more
                HookMath::Transform m;
                if (!sdk::naval::ship::EntityMatrix(te, &m)) continue;
                const float dx = m.M41 - mp[0], dy = m.M42 - mp[1];
                if (dx * dx + dy * dy > 1000000.0f || (best >= 0 && mx >= bestMax)) continue;
                best = k; bestMax = mx; bestHp = hp; bestM = m;
            }
            // a core tower is hit only 60 s after it is the last one standing, so a run shows whether the engine
            // fells it by itself (S-forts amendment 3)
            if (best >= 0 && bestMax >= kCoreMax) {
                if (!g_coreWaitUs) {
                    g_coreWaitUs = nowUs;
                    LOGI("[Fort] dev test: only the core tower (max %.0f) is left: waiting 60 s host %llu us\n", bestMax, (unsigned long long)net::HostNowUs());
                }
                if (nowUs - g_coreWaitUs < 60000000) best = -1;
            }
            if (best >= 0) {
                sdk::naval::fort::TowerHit t{};
                const float dx = bestM.M41 - mp[0], dy = bestM.M42 - mp[1];
                t.towerPos[0] = bestM.M41; t.towerPos[1] = bestM.M42; t.towerPos[2] = bestM.M43;
                memcpy(t.pos, t.towerPos, sizeof(t.pos));
                const float l = sqrtf(dx * dx + dy * dy);
                t.dir[0] = l > 0.5f ? dx / l : 0.0f; t.dir[1] = l > 0.5f ? dy / l : 0.0f;
                t.damage = 0.1f * bestMax; t.ammo = 0; t.volley = 0x7E5C0000u + (++s_test);
                const bool ok = sdk::naval::fort::Post(sdk::naval::fort::TowerEntity(towers[best]), mine, t);
                LOGI("[Fort] dev test hit on tower %p at %.1f %.1f %.1f (health %.2f / %.2f) volley %08X ok %d host %llu us\n", towers[best], t.towerPos[0],
                     t.towerPos[1], t.towerPos[2], bestHp, bestMax, t.volley, ok ? 1 : 0, (unsigned long long)net::HostNowUs());
            }
        }
    }
#endif
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        // the census (S-forts): the towers and forts within 1.5 km of our Jackdaw, so the dev test and the judge see
        // every tower, hit or not (the towers get no NavalFortEvent before a hit: the fort's own events, sub_189D510
        // types 0 / 10, carry the fort at +0x3C, not a tower)
        float mp[3], mq[4]; int nt = 0, nf = 0;
        sdk::naval::fort::FortInfo forts[8];
        bool at = mine && sdk::naval::ship::Pose(mine, mp, mq);
        const bool shipPose = at;
        if (!at) {   // ashore (the land capture): around the player
            HookMath::Transform pm;
            void* pl = sdk::world::LocalPlayerEntity();
            if (pl && sdk::naval::ship::EntityMatrix(pl, &pm)) { mp[0] = pm.M41; mp[1] = pm.M42; mp[2] = pm.M43; at = true; }
        }
        if (at) nf = sdk::naval::fort::Census(mp, 1500.0f, forts, 8, &nt);
        if (at) IconTick(mp, true);
        const sdk::naval::fort::Stats s = sdk::naval::fort::GetStats();
        void* towers[sdk::naval::fort::kKnownTowers]; const int n = sdk::naval::fort::KnownTowers(towers, sdk::naval::fort::kKnownTowers);
        LOGI("[Stats] forts handled=%u captured=%u dropped=%u tx=%u txFail=%u rx=%u rxDrop=%u pending=%d replayed=%u replayFail=%u noGhost=%u test=%u towers=%d census towers=%d forts=%d actions=%u capTx=%u capRx=%u capOwn=%u capApplied=%u capLate=%u capFail=%u ghostDrop=%u | down tx=%u rx=%u kill=%u already=%u missing=%u killFail=%u\n",
             s.handled, s.captured, s.dropped, s_tx, s_txFail, s_rx, s_rxDrop, g_inN, s_replayed, s_replayFail, s_noGhost, s_test, n, nt, nf,
             s_actions, s_capTx, s_capRx, s_capOwn, s_capApplied, s_capLate, s_capFail, s.ghostDropped,
             s_downTx, s_downRx, s_downKill, s_downAlready, s_downMissing, s_downKillFail);
        for (int k = 0; k < nf; ++k) {
            const sdk::naval::fort::FortInfo& f = forts[k];
            if (Track* t = TrackAt(f.pos)) {
                if (t->mgr != f.mgr) { t->mgr = f.mgr; t->gone = 0; t->destroyed = f.destroyed; }
                const bool first = !t->seen;
                t->seen = 1;
                // live 2026-12-06 (the owner's save): a fort whose defences fell before this session has no manager in the
                // world; its land capture (officer, war room, Commander) brings a new manager in, friendly, destroyed 0, with
                // the player ashore beside it. So a first sight that is friendly, ashore (no ship pose) within 250 m, is a
                // capture too. A captured fort revisited on foot is sent again; the partner keeps or ignores it.
                const float fdx = f.pos[0] - mp[0], fdy = f.pos[1] - mp[1];
                const bool ashoreNear = !shipPose && fdx * fdx + fdy * fdy <= 62500.0f;
                if (f.friendly == 0) t->everHostile = 1;
                if (f.friendly == 0 && Cfg().fortCapture) {   // a partner's capture kept from earlier: this fort is here now
                    for (int c = 0; c < g_capKeepN; ++c) {
                        if (fabsf(g_capKeep[c].pos[0] - f.pos[0]) > 50.0f || fabsf(g_capKeep[c].pos[1] - f.pos[1]) > 50.0f) continue;
                        const uint32_t type = g_capKeep[c].ptype == 2 ? 1u : g_capKeep[c].ptype;
                        const bool ok = sdk::naval::fort::ApplyTargetType(f.mgr, type) && sdk::naval::fort::Friendly(f.mgr) == 1;
                        if (ok) { ++s_capApplied; ++s_capLate; t->everHostile = 0; } else ++s_capFail;
                        LOGI("[Fort] capture from peer %u: fort at %.1f %.1f %.1f (here %.1f %.1f) applied late (kept) friendly 0 -> %d ok %d host %llu us\n",
                             g_capKeep[c].peer, g_capKeep[c].pos[0], g_capKeep[c].pos[1], g_capKeep[c].pos[2], f.pos[0], f.pos[1], sdk::naval::fort::Friendly(f.mgr),
                             ok ? 1 : 0, (unsigned long long)net::HostNowUs());
                        g_capKeep[c] = g_capKeep[--g_capKeepN];
                        break;
                    }
                }
                if (f.friendly == 1 && (t->everHostile || (first && ashoreNear)) && !t->captureSent && Cfg().fortCapture) {   // turned friendly, seen by the census
                    t->captureSent = 1;
                    sdk::naval::fort::ActionRec a{};
                    a.mgr = f.mgr; memcpy(a.pos, f.pos, sizeof(a.pos)); a.ptype = f.target; a.action = 0xFF;
                    LOGI("[Fort] fort %p at %.1f %.1f %.1f is friendly now (census, %s; target type %u) host %llu us\n", f.mgr, f.pos[0], f.pos[1], f.pos[2],
                         t->everHostile ? "seen hostile before" : "first seen friendly, ashore beside it", f.target, (unsigned long long)net::HostNowUs());
                    SendCapture(a);
                }
            }
            LOGI("[Fort] fort %p at %.1f %.1f %.1f range %.0f towers %u inRange %u destroyed %u target %u friendly %d playerHits %u playerDamage %.1f naval %p remaining %d host %llu us\n",
                 f.mgr, f.pos[0], f.pos[1], f.pos[2], f.range, f.towers, f.inRange, f.destroyed, f.target, f.friendly, f.hits, f.acc, f.naval,
                 f.naval ? (int)f.remaining : -1, (unsigned long long)net::HostNowUs());
        }
        for (int k = 0; k < n; ++k) {
            float mx = -1.0f, mn = -1.0f; const float hp = sdk::naval::fort::Health(towers[k], &mx, &mn);
            HookMath::Transform m;
            if (sdk::naval::ship::EntityMatrix(sdk::naval::fort::TowerEntity(towers[k]), &m))
                LOGI("[Fort] track tower at %.1f %.1f %.1f health %.2f / %.2f min %.2f disabled %d host %llu us\n", m.M41, m.M42, m.M43, hp, mx, mn,
                     sdk::naval::fort::Disabled(towers[k]) ? 1 : 0, (unsigned long long)net::HostNowUs());
        }
    }
}

}  // namespace

void Init() {
    if (!Cfg().forts) return;
    if (!Cfg().peerShip) LOGW("[Fort] needs PeerShip=1 (the partner's ghost is the attacker of a replayed hit)\n");
    if (sdk::naval::fort::Install()) LOGI("[Fort] on: tower hits cross copies (NavalFortEvent handler 0x017FA3D0)\n");
    else { LOGE("[Fort] tower handler detour refused: off\n"); return; }
    net::OnEventType(wire::kFortHit, &OnHit);
    if (Cfg().fortTowers) {
        net::OnEventType(wire::kFortDown, &OnDown);
        LOGI("[Fort] towers on: the host's down towers go down here (the engine's kind-4 kill, as DestroyAllTowers 0x01B94670)\n");
    }
    if (Cfg().fortCapture) {
        if (sdk::naval::fort::InstallCapture()) {
            net::OnEventType(wire::kFortCapture, &OnCapture);
            LOGI("[Fort] capture on: a fort turned friendly here is captured on the partner's copy (ActionFortTowerManager::Execute slot 0x026F7A50)\n");
        } else LOGE("[Fort] capture: the Execute slot was refused: capture sync off\n");
    }
    tick::Register("forts", 247, &Tick);
}

}  // namespace v2::forts

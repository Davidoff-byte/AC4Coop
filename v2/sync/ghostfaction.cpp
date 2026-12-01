// sync/ghostfaction ([Coop] GhostFaction, default 0; needs PeerShip). See engine/faction.h for the why.
// - Each ghost of a partner's Jackdaw gets the faction our own Jackdaw resolves to (once per ghost entity; a rebuilt ghost
//   gets it again), so this copy's AI ships judge it as they judge our own (player) ship.
// - [Dev] FactionProbeSec (DevTools): every N s, both ships' faction sources and EnemyOf of the nearest AI ships toward our
//   ship and toward the ghost. [Dev] GhostFactionAfterSec: the copy waits that long after the ghost appears (the A/B).
// Game tick only.
#include "ghostfaction.h"
#include "peership.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../core/mem.h"
#include "../engine/faction.h"
#include "../engine/npc.h"
#include "../engine/pvp.h"
#include "../engine/ship.h"
#include "../net/net.h"

#include <cmath>

namespace v2::ghostfaction {
namespace {

void*    g_doneEnt[4] = {};
void*    g_flagEnt[4] = {};
uint64_t g_seenUs[4] = {}, g_lastProbeUs = 0;
uint32_t s_copies = 0, s_fails = 0;

void LogInfo(const char* who, void* ent) {
    engine::faction::Info i;
    if (!engine::faction::Read(ent, &i)) { LOGI("[Faction] %s %p: none\n", who, ent); return; }
    LOGI("[Faction] %s %p: faction %08X vt %08X path %c | ai %08X +A4 %08X | logic1 %08X cell %08X | logic2 %08X cell %08X\n", who, ent,
         i.faction, i.factionVt, i.path, i.ai, i.aiFac, i.logic1, i.cell1, i.logic2, i.cell2);
}

bool     g_neutralLogged = false;
uint64_t g_lastNeutralStatsUs = 0, g_firstSeenUs = 0;

// [Coop] GhostNeutral: every ghost is registered with the EnemyOf detour; the switch goes on 2 s after a ghost first
// appears ([Dev] GhostNeutralAfterSec: N s, the A/B of S-ghostneutral)
void NeutralTick(uint64_t nowUs) {
    for (int p = 0; p < 4 && p < net::kMaxPeers; ++p) {
        void* ghost = p == net::SelfId() ? nullptr : peership::GhostEntity((unsigned char)p);
        engine::faction::SetGhostEnt(p, ghost);
        if (ghost && !g_firstSeenUs) g_firstSeenUs = nowUs;   // S-ghostneutral run 1: a rebuilt ghost restarted the timer
        if (!ghost || g_neutralLogged || !g_firstSeenUs) continue;
        uint64_t waitUs = 2000000;
#ifdef AC4COOP_DEVTOOLS
        if (Cfg().devGhostNeutralAfterSec > 0) waitUs = (uint64_t)Cfg().devGhostNeutralAfterSec * 1000000;
#endif
        if (nowUs - g_firstSeenUs < waitUs) continue;
        engine::faction::SetNeutral(true);
        g_neutralLogged = true;
        LOGI("[Faction] ghost of peer %d %p neutral on: ok 1 (EnemyOf answers 0 for any pair with a ghost) host %llu us\n", p, ghost,
             (unsigned long long)net::HostNowUs());
    }
    if (nowUs - g_lastNeutralStatsUs >= 30000000) {
        g_lastNeutralStatsUs = nowUs;
        LOGI("[Stats] ghostneutral on=%d neutralized=%u fireBlocked=%u\n", g_neutralLogged ? 1 : 0, engine::faction::Neutralized(), engine::faction::FireBlocked());
    }
}

#ifdef AC4COOP_DEVTOOLS
// ---- [Dev] TargetProbe and GhostStealthAfterSec (S-ghoststealth) -----------------------------------------------------
// S-ghostneutral run 3: the game never called EnemyOf about a ghost (all 56 answers were our own probe's 8 calls a minute)
// and no fire-at-target order aimed at it (fireBlocked 0), so the AI's targeting is elsewhere. The probe looks for where
// an attacking AI ship holds the ghost: every dword of its entity, GcLShip, components, AI object and services that
// equals the ghost's entity, handle cell, GcLShip, AI object or one of its components; one AI ship within 600 m that has
// not hit a ghost is scanned the same way (the control). Pure reads.
struct Want { uint32_t v; uint32_t tag; };   // tag: 0 entity, 1 handle, 2 GcLShip, 3 AI object, 0x100+vt low bits comp
const char* TagName(uint32_t t) { return t == 0 ? "entity" : t == 1 ? "handle" : t == 2 ? "GcLShip" : t == 3 ? "ai" : "component"; }

uint32_t g_scanBuf[0xB70 / 4];
int ScanRange(const char* who, uint32_t base, uint32_t size, const char* region, const Want* w, int nw) {
    if (!base || size > sizeof g_scanBuf || !mem::Read((const void*)(uintptr_t)base, g_scanBuf, size)) return 0;
    const uint32_t vt = g_scanBuf[0];
    int hits = 0;
    for (uint32_t i = 0; i < size / 4; ++i)
        for (int k = 0; k < nw; ++k)
            if (w[k].v && g_scanBuf[i] == w[k].v) {
                LOGI("[TargetProbe] %s %s %08X (vt %08X) +0x%03X = the ghost's %s %08X\n", who, region, base, vt, i * 4, TagName(w[k].tag), w[k].v);
                ++hits;
            }
    return hits;
}

uint32_t Comps(uint32_t e, uint32_t* out, int cap) {
    uint16_t n = 0; uint32_t data = 0;
    if (!e || !mem::Read(e + 0x66, &n) || n < 1 || n > cap || !mem::Read(e + 0x60, &data) || !data) return 0;
    return mem::Read((const void*)(uintptr_t)data, out, n * 4u) ? n : 0;
}

int ScanShip(const char* who, void* ship, const Want* w, int nw) {
    const uint32_t e = (uint32_t)(uintptr_t)ship;
    int hits = ScanRange(who, e, 0x400, "entity", w, nw);
    void* gcl = engine::ship::Logic(ship);
    hits += ScanRange(who, (uint32_t)(uintptr_t)gcl, 0xB70, "GcLShip", w, nw);
    uint32_t comps[96];
    const uint32_t n = Comps(e, comps, 96);
    for (uint32_t k = 0; k < n; ++k) hits += ScanRange(who, comps[k], 0x200, "component", w, nw);
    const uint32_t c = mem::ReadOr<uint32_t>(e + 0xE8, 0);
    hits += ScanRange(who, c, 0x200, "e8", w, nw);
    const uint32_t ai = c ? mem::ReadOr<uint32_t>(c + 0x1C, 0) : 0;
    hits += ScanRange(who, ai, 0x200, "ai", w, nw);
    uint32_t arr = 0; uint16_t ns = 0;
    if (ai && mem::Read(ai + 0x70, &arr) && mem::Read(ai + 0x76, &ns) && arr && ns && ns <= 64) {
        uint32_t svcs[64];
        if (mem::Read((const void*)(uintptr_t)arr, svcs, ns * 4u))
            for (int k = 0; k < ns; ++k) hits += ScanRange(who, svcs[k], 0x100, "service", w, nw);
    }
    const uint32_t g = (uint32_t)(uintptr_t)gcl;
    LOGI("[TargetProbe] %s %p: %d refs (components %u, GcLShip %08X detect +54C %u player +398 %u ai mode +9C %u) host %llu us\n", who, ship, hits, n, g,
         g ? mem::ReadOr<uint8_t>(g + 0x54C, 0xFF) : 0xFF, g ? mem::ReadOr<uint8_t>(g + 0x398, 0xFF) : 0xFF, g ? mem::ReadOr<uint32_t>(g + 0x9C, 0xFFFFFFFF) : 0xFFFFFFFF,
         (unsigned long long)net::HostNowUs());
    return hits;
}

uint32_t g_attSeen[16] = {};
int      g_probes = 0;

void ProbeTick(void* mine) {
    const int cap = Cfg().devTargetProbe;
    if (cap <= 0 || g_probes >= cap) return;
    const uint32_t att = engine::pvp::LastGhostAttacker();
    if (!att) return;
    for (uint32_t s : g_attSeen) if (s == att) return;
    void* ghost = nullptr;
    for (int p = 0; p < 4 && !ghost; ++p) if (p != net::SelfId()) ghost = peership::GhostEntity((unsigned char)p);
    if (!ghost || !engine::npc::Alive(ghost) || !engine::npc::Alive((void*)(uintptr_t)att)) return;
    g_attSeen[g_probes % 16] = att; ++g_probes;
    const uint32_t ge = (uint32_t)(uintptr_t)ghost;
    Want w[48]; int nw = 0;
    w[nw++] = { ge, 0 };
    w[nw++] = { mem::ReadOr<uint32_t>(ge + 0xC8, 0), 1 };
    w[nw++] = { (uint32_t)(uintptr_t)engine::ship::Logic(ghost), 2 };
    const uint32_t gc = mem::ReadOr<uint32_t>(ge + 0xE8, 0);
    w[nw++] = { gc ? mem::ReadOr<uint32_t>(gc + 0x1C, 0) : 0, 3 };
    uint32_t gcomps[40];
    const uint32_t gn = Comps(ge, gcomps, 40);
    for (uint32_t k = 0; k < gn && nw < 48; ++k) w[nw++] = { gcomps[k], 0x100 };
    ScanShip("ghost itself", ghost, w, 0);   // its own bytes, no matches asked
    ScanShip("attacker", (void*)(uintptr_t)att, w, nw);
    // the control: the nearest AI ship within 600 m of our ship that has not hit a ghost
    float me[3], q[4];
    if (!mine || !engine::ship::Pose(mine, me, q)) return;
    engine::ship::Hull list[64];
    const int n = engine::ship::List(list, 64);
    void* best = nullptr; float bd = 600.0f;
    for (int k = 0; k < n; ++k) {
        void* a = list[k].ent;
        if (!a || a == mine || a == ghost || (uint32_t)(uintptr_t)a == att) continue;
        bool seen = false;
        for (uint32_t s : g_attSeen) if (s == (uint32_t)(uintptr_t)a) seen = true;
        const float d = hypotf(list[k].pos[0] - me[0], list[k].pos[1] - me[1]);
        if (!seen && d < bd && engine::npc::Alive(a)) { bd = d; best = a; }
    }
    if (best) ScanShip("control", best, w, nw);
}

// GhostStealthAfterSec: ActionSetShipDetection's execute (sub_19F3860) on the ghost: GcLShip +0x54C (the byte the debug
// menu shows as "Naval Invisible: On" when 0, sub_13CB520) set 0, then a pooled NavalOrderEvent (sub_10828B0) type 40
// (+0x34) with +0xD7 = 0 posted to the ghost entity (sub_64D8C0); the GcLShip order handler sub_122DF00 case 40 counts it
// and signals dword_4DEADD8 on the first (non-player ships only: gcl +0x398 == 0)
void* g_stealthEnt[4] = {};
void StealthTick(uint64_t nowUs) {
    const int sec = Cfg().devGhostStealthAfterSec;
    if (sec <= 0) return;
    for (int p = 0; p < 4 && p < net::kMaxPeers; ++p) {
        void* ghost = p == net::SelfId() ? nullptr : peership::GhostEntity((unsigned char)p);
        if (!ghost || g_stealthEnt[p] == ghost || !g_seenUs[p] || nowUs - g_seenUs[p] < (uint64_t)sec * 1000000) continue;
        g_stealthEnt[p] = ghost;
        void* gcl = engine::npc::Alive(ghost) ? engine::ship::Logic(ghost) : nullptr;
        bool ok = false; uint8_t old = 0xFF;
        if (gcl && mem::ReadOr<uint8_t>((uintptr_t)gcl + 0x398, 1) == 0) {
            old = *(volatile uint8_t*)((uintptr_t)gcl + 0x54C);
            *(volatile uint8_t*)((uintptr_t)gcl + 0x54C) = 0;
            uint8_t* ev = (uint8_t*)((void*(__cdecl*)())0x010828B0u)();
            if (ev) {
                *(int32_t*)(ev + 0x34) = 40;
                *(ev + 0xD7) = 0;
                ((void(__thiscall*)(void*, void*))0x0064D8C0u)(ev, ghost);
                ok = true;
            }
        }
        LOGI("[Faction] ghost of peer %d %p stealth on: ok %d (gcl %p detect +54C %u -> 0, order 40) host %llu us\n", p, ghost, ok ? 1 : 0, gcl, old,
             (unsigned long long)net::HostNowUs());
    }
}
#endif

void Tick(void*, uint64_t nowUs) {
    void* mine = engine::ship::PlayerShip();
    for (int p = 0; p < 4 && p < net::kMaxPeers; ++p) {
        void* ghost = p == net::SelfId() ? nullptr : peership::GhostEntity((unsigned char)p);
        if (!ghost) { g_seenUs[p] = 0; g_doneEnt[p] = nullptr; continue; }
        if (g_doneEnt[p] && g_doneEnt[p] != ghost) { g_doneEnt[p] = nullptr; g_seenUs[p] = nowUs; }   // a rebuilt ghost
        if (!g_seenUs[p]) g_seenUs[p] = nowUs;
        if (!Cfg().ghostFaction || g_doneEnt[p] == ghost || !mine) continue;
        uint64_t waitUs = 2000000;   // let a fresh ghost settle
#ifdef AC4COOP_DEVTOOLS
        if (Cfg().devGhostFactionAfterSec > 0) waitUs = (uint64_t)Cfg().devGhostFactionAfterSec * 1000000;
#endif
        if (nowUs - g_seenUs[p] < waitUs) continue;
        const char path = engine::faction::Copy(ghost, mine);
        g_doneEnt[p] = ghost;
        if (path) ++s_copies; else ++s_fails;
        LOGI("[Faction] ghost of peer %d %p given our ship's faction: path %c host %llu us\n", p, ghost, path ? path : '-',
             (unsigned long long)net::HostNowUs());
        LogInfo("ghost after", ghost);
    }
    if (Cfg().ghostNeutral) NeutralTick(nowUs);
#ifdef AC4COOP_DEVTOOLS
    ProbeTick(mine);
    StealthTick(nowUs);
    // [Dev] GhostPlayerFlagAfterSec (S-ghostflag, an experiment): N s after a ghost appears its GcLShip's player-ship byte
    // (+0x398, read by IsPlayerShip = vfunc 184 sub_121F100 `mov al,[ecx+398h]`) is set, to learn whether the AI's sparing
    // of the player's ship (S-faction run 1: same faction, same EnemyOf for our ship and the ghost) keys on it
    if (const int sec = Cfg().devGhostPlayerFlagAfterSec; sec > 0) {
        for (int p = 0; p < 4 && p < net::kMaxPeers; ++p) {
            void* ghost = p == net::SelfId() ? nullptr : peership::GhostEntity((unsigned char)p);
            if (!ghost || g_flagEnt[p] == ghost || !g_seenUs[p] || nowUs - g_seenUs[p] < (uint64_t)sec * 1000000) continue;
            g_flagEnt[p] = ghost;
            void* gcl = engine::ship::Logic(ghost);
            const bool ok = gcl && engine::faction::SetPlayerShipFlag(gcl, ghost);
            LOGI("[Faction] ghost of peer %d %p player-ship flag set: ok %d (gcl %p) host %llu us\n", p, ghost, ok ? 1 : 0, gcl,
                 (unsigned long long)net::HostNowUs());
        }
    }
    if (const int sec = Cfg().devFactionProbeSec; sec > 0 && mine && nowUs - g_lastProbeUs >= (uint64_t)sec * 1000000) {
        g_lastProbeUs = nowUs;
        void* ghost = nullptr;
        for (int p = 0; p < 4 && !ghost; ++p) if (p != net::SelfId()) ghost = peership::GhostEntity((unsigned char)p);
        LogInfo("own", mine);
        if (ghost) LogInfo("ghost", ghost);
        float me[3], q[4];
        if (engine::ship::Pose(mine, me, q)) {
            engine::ship::Hull list[64];
            const int n = engine::ship::List(list, 64);
            int shown = 0;
            for (int k = 0; k < n && shown < 4; ++k) {
                void* a = list[k].ent;
                if (!a || a == mine || a == ghost) continue;
                const float d = hypotf(list[k].pos[0] - me[0], list[k].pos[1] - me[1]);
                if (d > 600.0f) continue;
                ++shown;
                engine::faction::Info ai;
                engine::faction::Read(a, &ai);
                LOGI("[Faction] ai ship %p %.0f m: faction %08X path %c | enemyOf(ai, own) %d enemyOf(ai, ghost) %d enemyOf(own, ai) %d enemyOf(ghost, ai) %d host %llu us\n",
                     a, d, ai.faction, ai.path, engine::faction::EnemyOf(a, mine), ghost ? engine::faction::EnemyOf(a, ghost) : -1,
                     engine::faction::EnemyOf(mine, a), ghost ? engine::faction::EnemyOf(ghost, a) : -1, (unsigned long long)net::HostNowUs());
            }
        }
    }
#endif
}

}  // namespace

void Init() {
    bool probe = false;
#ifdef AC4COOP_DEVTOOLS
    probe = Cfg().devFactionProbeSec > 0 || Cfg().devGhostPlayerFlagAfterSec > 0 || Cfg().devTargetProbe > 0 || Cfg().devGhostStealthAfterSec > 0;
#endif
    if (!Cfg().ghostFaction && !Cfg().ghostNeutral && !probe) return;
    if (!Cfg().peerShip) { LOGW("[Faction] GhostFaction needs PeerShip: off\n"); return; }
    if (Cfg().ghostNeutral && !engine::faction::InstallNeutral()) LOGE("[Faction] EnemyOf detour refused: no GhostNeutral\n");
    tick::Register("ghostfaction", 248, &Tick);   // after peership (245) and shipfire (246)
    LOGI("[Faction] on (copy %d): a partner's ghost takes our ship's faction (ResolveFaction 0x0133A4C0)\n", Cfg().ghostFaction);
}

}  // namespace v2::ghostfaction

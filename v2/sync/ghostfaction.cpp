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
#include "../engine/faction.h"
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
    probe = Cfg().devFactionProbeSec > 0 || Cfg().devGhostPlayerFlagAfterSec > 0;
#endif
    if (!Cfg().ghostFaction && !Cfg().ghostNeutral && !probe) return;
    if (!Cfg().peerShip) { LOGW("[Faction] GhostFaction needs PeerShip: off\n"); return; }
    if (Cfg().ghostNeutral && !engine::faction::InstallNeutral()) LOGE("[Faction] EnemyOf detour refused: no GhostNeutral\n");
    tick::Register("ghostfaction", 248, &Tick);   // after peership (245) and shipfire (246)
    LOGI("[Faction] on (copy %d): a partner's ghost takes our ship's faction (ResolveFaction 0x0133A4C0)\n", Cfg().ghostFaction);
}

}  // namespace v2::ghostfaction

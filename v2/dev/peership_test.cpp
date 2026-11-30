// DevTools only: [Dev] PeerShipTest=1 on the guest. Phase 4b-E's first build against the oracle pre-registered in
// docs/v2/evidence/ghost-lifecycle-2026-11-30.md section B (as amended in tools/scenarios/S-ghost-build.ps1): 30 s after
// the guest is at its helm with a learned AI ship spec, one Jackdaw is built by the engine's spawner with the player
// ship's template (engine/spawnlib WantJackdaw), checked, removed with World::RemoveEntity 10 s later, and a second one
// is built and kept alive for the rig's world change. Lines: "[Ghost] ...".
#include "peership_test.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/ship.h"
#include "../engine/spawnlib.h"
#include "../net/net.h"

#include <cstdint>

namespace v2::dev {
namespace {

enum class St { Wait, Asked, Built, Removed, Done };
St       g_st = St::Wait;
int      g_n = 0;                 // builds so far
void*    g_ent = nullptr;
uint64_t g_t0 = 0, g_tAsk = 0, g_tBuilt = 0, g_tRemoved = 0;

bool Check(void* e, void* mine, const char* when) {
    engine::ship::Hull hs[128];
    const int nh = engine::ship::List(hs, 128);
    bool inList = false;
    for (int i = 0; i < nh; ++i) if (hs[i].ent == e) inList = true;
    const uint8_t cls = engine::ship::ClassOf(e);
    uint32_t a[96], b[96];
    const int na = engine::ship::ComponentPtrs(e, a, 96), nb = mine ? engine::ship::ComponentPtrs(mine, b, 96) : 0;
    int shared = 0;
    for (int i = 0; i < na; ++i) for (int k = 0; k < nb; ++k) if (a[i] && a[i] == b[k]) ++shared;
    const uint32_t ga = engine::ship::GuidanceObject(e), gb = mine ? engine::ship::GuidanceObject(mine) : 0;
    float p[3] = {}, q[4] = {};
    engine::ship::Pose(e, p, q);
    // S-ghost-build amendment before run 2: the GuidanceSystem check is recorded only (run 1: 0 on both ships, no component
    // of vt 0x01E4B160 in either array, so it cannot show sharing this way)
    const bool pass = inList && cls == engine::ship::kJackdaw && e != mine && mine && na > 0 && shared == 0;
    LOGI("[Ghost] check %s build %d: ent %p inList %d class %u local %p comps %d/%d shared %d guidance+30 %08X vs local %08X pos %.1f %.1f %.1f\n",
         when, g_n, e, inList ? 1 : 0, (unsigned)cls, mine, na, nb, shared, ga, gb, p[0], p[1], p[2]);
    return pass;
}

void Tick(void*, uint64_t nowUs) {
    if (g_st == St::Done || net::IsHost()) return;
    void* mine = engine::ship::PlayerShip();
    switch (g_st) {
    case St::Wait:
        if (!mine) { g_t0 = 0; return; }
        if (!g_t0) { g_t0 = nowUs; return; }
        if (nowUs - g_t0 < 30000000) return;
        if (engine::spawnlib::WantJackdaw(0x7A000001u + g_n)) { g_st = St::Asked; g_tAsk = nowUs; LOGI("[Ghost] build %d asked\n", g_n + 1); }
        return;
    case St::Asked: {
        uint32_t tag = 0;
        void* e = engine::spawnlib::TakeJackdaw(&tag);
        if (!e) {
            if (nowUs - g_tAsk > 30000000) { LOGW("[Ghost] build %d: no Jackdaw built in 30 s\n", g_n + 1); g_st = St::Done; }
            return;
        }
        ++g_n; g_ent = e; g_tBuilt = nowUs; g_st = St::Built;
        LOGI("[Ghost] build %d done: ent %p tag %08X\n", g_n, e, tag);
        return;
    }
    case St::Built:
        if (nowUs - g_tBuilt < 10000000) return;
        LOGI("[Ghost] oracle build %d: %s\n", g_n, Check(g_ent, mine, "10s") ? "PASS" : "FAIL");
        if (g_n == 1) {
            engine::ship::Remove(g_ent);
            LOGI("[Ghost] removed build 1 (%p) with World::RemoveEntity\n", g_ent);
            g_ent = nullptr; g_tRemoved = nowUs; g_st = St::Removed;
        } else {
            LOGI("[Ghost] second build alive (%p), ready for the world change\n", g_ent);
            g_st = St::Done;
        }
        return;
    case St::Removed:
        if (nowUs - g_tRemoved < 5000000) return;
        LOGI("[Ghost] alive 5 s after the removal\n");
        g_st = St::Wait; g_t0 = nowUs - 30000000;   // ask build 2 now
        return;
    default: return;
    }
}

}  // namespace

void InitPeerShipTest() {
    if (!Cfg().devPeerShipTest) return;
    if (!Cfg().aiShips || !Cfg().shipReplay) { LOGE("[Ghost] test needs AiShips=1 and ShipReplay=1 - off\n"); return; }
    tick::Register("peership-test", 810, &Tick);
    LOGI("[Ghost] 4b-E test armed (guest only)\n");
}

}  // namespace v2::dev

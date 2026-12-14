// SDK example plugins (DevTools builds only; [Dev] SdkExamples bitmask, default 0). Each one is a complete, small
// feature written only against v2/sdk - the way a co-op feature is meant to be written. docs/v2/sdk/README.md walks
// through them.
//
//   1  feed    follow the spawn feed: log every finished spawn of any kind (NPC, ship, Jackdaw, puppet, object)
//   2  guards  every 5 s, the guards within 30 m of the player: life, fight archetype, awareness (read-only)
//   4  object  F7 clones the nearest barrel 3 m in front of the player through sdk::spawn::object
#ifdef AC4COOP_DEVTOOLS
#include "examples.h"
#include "../sdk.h"
#include "../../core/config.h"
#include "../../core/log.h"
#include "../../core/tick.h"

#include <windows.h>
#include <cstring>

namespace v2::sdk::examples {
namespace {

// ---- 1: the spawn feed ----------------------------------------------------------------------------------------------
void FeedTick(void*, uint64_t) {
    static uint32_t s_cursor = 0;                 // this reader's own place in the stream
    spawn::Done d[16];
    uint32_t lost = 0;
    const int n = spawn::ReadDone(&s_cursor, d, 16, &lost);
    if (lost) LOGW("[SdkEx] feed: %u record(s) lost (more than %u spawns between two ticks)\n", lost, spawn::Feed::kCap);
    for (int i = 0; i < n; ++i) {
        float p[3] = {};
        const bool live = d[i].gen == tick::WorldGen() && entity::Ref{ (void*)d[i].ent, d[i].handle }.Valid();   // the handle noted with it: never a reused address
        if (live) entity::Position((void*)d[i].ent, p);
        LOGI("[SdkEx] feed #%u %s tag %08X cls %u ent %p %s (%.1f, %.1f, %.1f)\n", d[i].seq, spawn::MadeName(d[i].made),
             d[i].tag, d[i].cls, (void*)d[i].ent, live ? "alive" : "gone", p[0], p[1], p[2]);
    }
}

// ---- 2: guards around the player (read-only) --------------------------------------------------------------------------
void GuardsTick(void*, uint64_t nowUs) {
    static uint64_t s_last = 0;
    if (nowUs - s_last < 5000000) return;
    s_last = nowUs;
    void* me = world::LocalPlayerEntity();
    float c[3];
    if (!me || !entity::Position(me, c)) return;
    static ai::Guard g[64];
    const float centers[1][3] = { { c[0], c[1], c[2] } };
    const int n = ai::Scan(centers, 1, 30.0f, true, g, 64);
    LOGI("[SdkEx] guards: %d fighter(s) within 30 m\n", n);
    for (int i = 0; i < n && i < 8; ++i) {
        ai::Aware a;
        const bool aw = ai::AwarenessOf(g[i].ent, a);
        LOGI("[SdkEx]   %p arch %04X life %u/%u%s type %d stage %u aware %u/%u react %u\n", g[i].ent, g[i].arch, g[i].hp,
             g[i].maxHp, g[i].dead ? " dead" : "", entity::FighterType(g[i].ent), g[i].stage, aw ? a.s7c : 0, aw ? a.s7e : 0,
             aw ? a.react : 0);
    }
}

// ---- 4: clone the nearest barrel ----------------------------------------------------------------------------------------
bool Pressed(int vk) {
    static bool s_down[256];
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool edge = down && !s_down[vk & 0xFF];
    s_down[vk & 0xFF] = down;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return edge && pid == GetCurrentProcessId();   // only when the game has the focus
}

void ObjectTick(void*, uint64_t) {
    if (!Pressed(VK_F7)) return;
    if (!spawn::object::Ready()) { LOGW("[SdkEx] object: the object SDK gate failed: off\n"); return; }
    void* w = world::CurrentWorld();
    void* me = world::LocalPlayerEntity();
    float c[3], f[2];
    if (!w || !me || !entity::Position(me, c) || !entity::Facing(me, f)) return;
    static uint32_t ents[60000];
    const int n = spawn::object::WorldEntityList(w, ents, 60000);
    void* best = nullptr; float bestD = 40.0f * 40.0f;
    char desc[256];
    for (int i = 0; i < n; ++i) {
        float p[3];
        if (!spawn::object::Position((void*)ents[i], p)) continue;
        const float d = (p[0] - c[0]) * (p[0] - c[0]) + (p[1] - c[1]) * (p[1] - c[1]) + (p[2] - c[2]) * (p[2] - c[2]);
        if (d >= bestD) continue;
        spawn::object::DescribeEntity((void*)ents[i], desc, sizeof(desc));
        if (strstr(desc, "BarrelSound")) { best = (void*)ents[i]; bestD = d; }
    }
    if (!best) { LOGI("[SdkEx] object: no barrel within 40 m\n"); return; }
    void* e = spawn::object::Spawn(best, w, c[0] + 3.0f * f[0], c[1] + 3.0f * f[1], c[2] + 0.5f);
    LOGI("[SdkEx] object: cloned barrel %p -> %p (%s)\n", best, e, e ? "in the spawn feed" : "FAILED");
}

}  // namespace

void Init() {
    const int m = Cfg().devSdkExamples;
    if (m & 1) tick::Register("sdkex-feed", 970, &FeedTick);
    if (m & 2) tick::Register("sdkex-guards", 971, &GuardsTick);
    if (m & 4) tick::Register("sdkex-object", 972, &ObjectTick);
    if (m) LOGI("[SdkEx] examples on: mask %d (1 feed, 2 guards, 4 F7 object)\n", m);
    InitCensus();
}

}  // namespace v2::sdk::examples
#endif

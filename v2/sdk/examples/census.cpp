// SDK census ([Dev] SdkCensusSec=N, DevTools only): every N s in a world (10 snapshots at most), every entity of the
// current world goes to <log folder>\spawn_census_<pid>_<n>.tsv: description (class and components), position, the
// spawn key and its kind when the entity was built through a spawn request, the NPC archetype. Two copies standing at
// the same spot are compared by tools/census_match.py: per description, how many entities have a match on the other
// copy (by spawn key, else within 1 m), which sorts the world into "same on both copies" (bind natively), "differs"
// (replay from the owner) and "only one side" (streaming / story). Pure reads on the game tick; writes a file.
#ifdef AC4COOP_DEVTOOLS
#include "examples.h"
#include "../sdk.h"
#include "../../core/config.h"
#include "../../core/log.h"
#include "../../core/paths.h"
#include "../../core/tick.h"

#include <windows.h>
#include <cstdio>

namespace v2::sdk::examples {
namespace {

constexpr int kMaxShots = 10;
constexpr int kMax = 60000;
uint32_t g_ents[kMax];

void Snapshot(int shot) {
    void* w = world::CurrentWorld();
    if (!w) return;
    const int n = spawn::object::WorldEntityList(w, g_ents, kMax);
    if (n < 0) { LOGW("[Census] world entity list unreadable (%d)\n", n); return; }
    char leaf[64], path[MAX_PATH];
    _snprintf_s(leaf, sizeof(leaf), _TRUNCATE, "spawn_census_%u_%d.tsv", GetCurrentProcessId(), shot);
    Paths::LogPath(path, sizeof(path), leaf);
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") || !f) { LOGE("[Census] cannot write %s\n", path); return; }
    float me[3] = {};
    if (void* p = world::LocalPlayerEntity()) entity::Position(p, me);
    fprintf(f, "# census v1 pid %u shot %d gen %u player %.2f %.2f %.2f entities %d\n", GetCurrentProcessId(), shot,
            tick::WorldGen(), me[0], me[1], me[2], n);
    fprintf(f, "desc\tx\ty\tz\tkey\tkind\tarch\n");
    char desc[512];
    int keyed = 0;
    for (int i = 0; i < n; ++i) {
        void* e = (void*)g_ents[i];
        float p[3];
        if (!spawn::object::Position(e, p)) continue;
        spawn::object::DescribeEntity(e, desc, sizeof(desc));
        uint64_t key = 0; uint8_t kind = 0xFF;
        if (spawn::keys::Of(e, &key, &kind)) ++keyed;
        fprintf(f, "%s\t%.2f\t%.2f\t%.2f\t%016llX\t%d\t%04X\n", desc, p[0], p[1], p[2], (unsigned long long)key,
                kind == 0xFF ? -1 : (int)kind, entity::ArchOf(e));
    }
    fclose(f);
    LOGI("[Census] shot %d: %d entities (%d built by spawn request) -> %s\n", shot, n, keyed, path);
}

void CensusTick(void*, uint64_t nowUs) {
    static uint64_t s_last = 0; static int s_shot = 0;
    spawn::keys::Drain();                       // spawn keys of bodies built since the last tick
    if (s_shot >= kMaxShots || !tick::InWorld()) return;
    if (!s_last) { s_last = nowUs; return; }
    if (nowUs - s_last < (uint64_t)Cfg().devSdkCensusSec * 1000000) return;
    s_last = nowUs;
    Snapshot(++s_shot);
}

}  // namespace

void InitCensus() {
    if (Cfg().devSdkCensusSec <= 0) return;
    if (!spawn::keys::Install()) LOGW("[Census] spawn-key hooks refused: the census has positions only\n");
    tick::Register("sdk-census", 973, &CensusTick);
    LOGI("[Census] on: a world snapshot every %d s, %d at most\n", Cfg().devSdkCensusSec, kMaxShots);
}

}  // namespace v2::sdk::examples
#endif

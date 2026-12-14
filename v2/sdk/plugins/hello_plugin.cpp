// A drop-in plugin, complete (sdk/plugin.h): copy this file, rename the id, add it to AC4Coop2.vcxproj. Nothing else
// changes. Off unless [Dev] SdkExamples has bit 8 (read in every build), so the shipped mod behaves the same with it compiled in.
//
// What it shows: the partner's body (the puppet) as a held entity::Ref, checked with Valid() before every read; the
// co-op class it runs as; and the spawn feed from its own cursor, counting what finished since the last line.
#include "../sdk.h"
#include "../plugin.h"
#include "../../core/config.h"
#include "../../core/log.h"
#include "../../core/tick.h"

using namespace v2::sdk;

namespace {

void HelloTick(void*, uint64_t nowUs) {
    static uint64_t s_last = 0;
    static uint32_t s_cursor = 0;                      // this plugin's own place in the spawn feed
    spawn::Done d[32];
    static uint32_t s_spawns = 0;
    for (int n; (n = spawn::ReadDone(&s_cursor, d, 32)) > 0;) s_spawns += (uint32_t)n;
    if (nowUs - s_last < 10000000) return;            // a line every 10 s
    s_last = nowUs;
    const entity::Ref me = entity::Ref::Of(world::LocalPlayerEntity());
    float p[3] = {};
    if (!me.Valid() || !entity::Position(me.ent, p)) return;
    void* human = entity::HumanOf(me.ent);
    const int kind = human ? coop::KindOf(human) : -1;
    LOGI("[Hello] player at (%.1f, %.1f, %.1f), class %s, %u spawn(s) finished in 10 s, world gen %u\n", p[0], p[1], p[2],
         kind >= 0 ? coop::ClassName(kind) : "engine Human", s_spawns, v2::tick::WorldGen());
    s_spawns = 0;
}

}  // namespace

AC4COOP_PLUGIN(hello) {
    if (!(v2::Cfg().devSdkExamples & 8)) return;
    v2::tick::Register("plugin-hello", 975, &HelloTick);
}

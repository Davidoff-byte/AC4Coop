// sdk/spawn: the spawn feed's one instance (sdk/spawnfeed.h). Game tick only: every writer (the Take / AddToWorld /
// Spawn wrappers in sdk/spawn.h and sdk/puppet.h) and reader runs there, so no lock.
#include "spawn.h"
#include "entity.h"
#include "../core/log.h"
#include "../core/tick.h"

namespace v2::sdk::spawn {
namespace {
Feed g_feed;
}  // namespace

void Note(Made made, uint32_t tag, uint32_t cls, void* ent) {
    Done d;
    d.made = made; d.gen = tick::WorldGen(); d.tag = tag; d.cls = cls; d.ent = (uintptr_t)ent;
    d.handle = ent ? entity::HandleOf(ent) : 0u;
    g_feed.Push(d);
}

int ReadDone(uint32_t* cursor, Done* out, int cap, uint32_t* lost) { return g_feed.Read(cursor, out, cap, lost); }

const Feed& Fed() { return g_feed; }

void InstallFeedStats() {
    tick::Register("sdk-spawnfeed", 960, [](void*, uint64_t nowUs) {
        static uint64_t s_last = 0; static uint32_t s_shown = 0;
        if (g_feed.Last() == s_shown || nowUs - s_last < 30000000) return;
        s_last = nowUs; s_shown = g_feed.Last();
        const Stale st = GetStale();
        LOGI("[Stats] spawnfeed total=%u npc=%u ship=%u jackdaw=%u puppet=%u object=%u | old-world builds dropped fly=%u done=%u\n",
             g_feed.Last(), g_feed.Count(Made::Npc), g_feed.Count(Made::Ship), g_feed.Count(Made::Jackdaw),
             g_feed.Count(Made::Puppet), g_feed.Count(Made::Object), st.fly, st.done);
    });
}

}  // namespace v2::sdk::spawn

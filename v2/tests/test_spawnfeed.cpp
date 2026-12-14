// sdk/spawnfeed.h: one ordered stream of finished spawns, many readers, bounded ring.
#include "test.h"
#include "../sdk/spawnfeed.h"

using namespace v2::sdk::spawn;

static Done D(Made m, uint32_t tag, uintptr_t ent) { Done d; d.made = m; d.tag = tag; d.ent = ent; return d; }

TEST(spawnfeed_order_and_two_readers) {
    static Feed f;
    f = Feed();
    f.Push(D(Made::Npc, 7, 0x100));
    f.Push(D(Made::Ship, 9, 0x200));
    f.Push(D(Made::Puppet, 0, 0x300));
    uint32_t a = 0, b = 0, lost = 99;
    Done out[8];
    CHECK(f.Read(&a, out, 2, &lost) == 2);
    CHECK(lost == 0);
    CHECK(out[0].seq == 1 && out[0].made == Made::Npc && out[0].tag == 7 && out[0].ent == 0x100);
    CHECK(out[1].seq == 2 && out[1].made == Made::Ship);
    CHECK(f.Read(&a, out, 8) == 1);                  // the rest
    CHECK(out[0].seq == 3 && out[0].made == Made::Puppet);
    CHECK(f.Read(&a, out, 8) == 0);                  // nothing new
    CHECK(f.Read(&b, out, 8) == 3);                  // the second reader still sees all three: nobody takes records
    CHECK(f.Count(Made::Npc) == 1 && f.Count(Made::Ship) == 1 && f.Count(Made::Jackdaw) == 0);
    f.Push(D(Made::Object, 0, 0x400));
    CHECK(f.Read(&a, out, 8) == 1 && out[0].seq == 4 && out[0].made == Made::Object);
}

TEST(spawnfeed_overrun_reports_lost) {
    static Feed f;
    f = Feed();
    uint32_t cur = 0, lost = 0;
    Done out[Feed::kCap];
    CHECK(f.Read(&cur, out, 1, &lost) == 0 && cur == 1);   // reading from the start: the next record it wants is seq 1
    for (uint32_t i = 0; i < Feed::kCap + 10; ++i) f.Push(D(Made::Npc, i, i));
    const int n = f.Read(&cur, out, (int)Feed::kCap, &lost);
    CHECK(lost == 10);                               // seq 1..10 were overwritten
    CHECK(n == (int)Feed::kCap);
    CHECK(out[0].seq == 11 && out[0].tag == 10);     // the oldest still held
    CHECK(out[n - 1].seq == Feed::kCap + 10);
    CHECK(cur == Feed::kCap + 11);
    CHECK(f.Last() == Feed::kCap + 10);
}

TEST(spawnfeed_late_reader_lost_nothing) {   // audit 2026-12-14: a reader starting after kCap spawns was told it lost them
    static Feed f;
    f = Feed();
    for (uint32_t i = 0; i < Feed::kCap + 10; ++i) f.Push(D(Made::Npc, i, i));
    uint32_t cur = 0, lost = 99;
    Done out[Feed::kCap];
    const int n = f.Read(&cur, out, (int)Feed::kCap, &lost);
    CHECK(lost == 0);
    CHECK(n == (int)Feed::kCap && out[0].seq == 11);   // it still gets every record held
}

TEST(spawnfeed_names) {
    CHECK(MadeName(Made::Jackdaw)[0] == 'j');
    CHECK(MadeName((Made)0)[0] == '?');
}

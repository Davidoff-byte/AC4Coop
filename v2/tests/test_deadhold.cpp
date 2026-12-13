// engine/deadhold.h: the table behind [Coop] ReplicaDieHold. Synthetic: it proves the refusal rule (engine requests on a
// held body refused, ours and other bodies' pass, a freed body's slot dropped), not that AC4 routes its idle through it.
#include "test.h"
#include "../engine/deadhold.h"

#include <thread>
#include <vector>

using v2::deadhold::Table;
using v2::deadhold::Verdict;

namespace {
bool Alive(uintptr_t, uint32_t) { return true; }
bool Gone(uintptr_t, uint32_t) { return false; }
constexpr uint32_t kIdle = 0x5BE5AA3Eu, kDeath = 0x6C6401F7u;
}  // namespace

TEST(deadhold_empty_passes) {
    Table<8> t;
    CHECK(t.Count() == 0);
    CHECK(t.Decide(0x1000, kIdle, false, Alive) == Verdict::Pass);
}

TEST(deadhold_blocks_engine_passes_ours) {
    Table<8> t;
    CHECK(t.Add(0x1000, 0xA000, 7));
    CHECK(t.Decide(0x1000, kIdle, false, Alive) == Verdict::Block);   // the Ground chart's idle on the corpse
    CHECK(t.Decide(0x1000, kDeath, true, Alive) == Verdict::Pass);    // our replay of the death action
    CHECK(t.Decide(0x2000, kIdle, false, Alive) == Verdict::Pass);    // another (living) body
    uint32_t n = 0, last = 0;
    CHECK(t.Blocked(0x1000, n, last) && n == 1 && last == kIdle);
    CHECK(!t.Blocked(0x2000, n, last));
}

TEST(deadhold_stale_body_dropped) {
    Table<8> t;
    CHECK(t.Add(0x1000, 0xA000, 7));
    CHECK(t.Decide(0x1000, kIdle, false, Gone) == Verdict::Stale);    // the engine freed the body; its ac may be reused
    CHECK(t.Count() == 0);
    CHECK(t.Decide(0x1000, kIdle, false, Alive) == Verdict::Pass);    // a new body on the same address is not held
}

TEST(deadhold_valid_sees_slot_fields) {
    Table<8> t;
    CHECK(t.Add(0x1000, 0xA000, 7));
    uintptr_t gotEnt = 0; uint32_t gotHandle = 0;
    auto rec = [&](uintptr_t e, uint32_t h) { gotEnt = e; gotHandle = h; return true; };
    CHECK(t.Decide(0x1000, kIdle, false, rec) == Verdict::Block);
    CHECK(gotEnt == 0xA000 && gotHandle == 7);
    CHECK(t.Add(0x1000, 0xB000, 9));                                     // re-add updates, no second slot
    CHECK(t.Count() == 1);
    CHECK(t.Decide(0x1000, kIdle, false, rec) == Verdict::Block);
    CHECK(gotEnt == 0xB000 && gotHandle == 9);
}

TEST(deadhold_remove_and_full) {
    Table<2> t;
    CHECK(t.Add(0x1000, 1, 1));
    CHECK(t.Add(0x2000, 2, 2));
    CHECK(!t.Add(0x3000, 3, 3));                                         // full: refused, not overwritten
    CHECK(t.Decide(0x1000, kIdle, false, Alive) == Verdict::Block);
    CHECK(t.Remove(0x1000));
    CHECK(!t.Remove(0x1000));
    CHECK(t.Decide(0x1000, kIdle, false, Alive) == Verdict::Pass);
    CHECK(t.Add(0x3000, 3, 3));
    CHECK(t.Count() == 2);
    t.Clear();
    CHECK(t.Count() == 0);
    CHECK(!t.Add(0, 1, 1));                                              // no ActionComponent: nothing held
}

TEST(deadhold_concurrent_decide_vs_add_remove) {
    Table<16> t;
    std::atomic<bool> stop{false};
    std::atomic<int> wrongBlocks{0};
    std::thread reader([&] {
        while (!stop.load()) {
            for (uintptr_t ac = 0x100; ac < 0x100 + 32 * 0x10; ac += 0x10) {
                const Verdict v = t.Decide(ac, kIdle, false, Alive);
                if (v == Verdict::Block && (ac & 0x10)) wrongBlocks.fetch_add(1);   // odd slots are never held
                if (t.Decide(ac, kIdle, true, Alive) != Verdict::Pass) wrongBlocks.fetch_add(1);
            }
        }
    });
    for (int round = 0; round < 2000; ++round) {
        for (uintptr_t ac = 0x100; ac < 0x100 + 32 * 0x10; ac += 0x20) t.Add(ac, ac, 1);
        for (uintptr_t ac = 0x100; ac < 0x100 + 32 * 0x10; ac += 0x20) t.Remove(ac);
    }
    stop.store(true);
    reader.join();
    CHECK(wrongBlocks.load() == 0);
    CHECK(t.Count() == 0);
}

// engine/deadctx.h: the preconditions behind [Coop] ReplicaDieContext. Synthetic: it proves that nothing is changed on a
// body the engine's own Die would not take (or whose Dead chart slot is unreadable), not that the switch works in AC4.
#include "test.h"
#include "../engine/deadctx.h"

using namespace v2::deadctx;

namespace {
Ground Good() {
    Ground g;
    g.human = 0x10000; g.ground = 0x20000; g.fsm = 0x30000; g.path = 0x40000;
    g.current = g.ground; g.fsmActor = g.human; g.kind = 2; g.t14 = true;
    return g;
}
}  // namespace

TEST(deadctx_ground_ok) { CHECK(CheckGround(Good()) == 0); }

TEST(deadctx_ground_refusals) {
    Ground g = Good(); g.human = 0;            CHECK(CheckGround(g) == kNoHuman);
    g = Good(); g.ground = 0;                  CHECK(CheckGround(g) == kNoGround);
    g = Good(); g.fsm = 0;                     CHECK(CheckGround(g) == kNoGround);
    g = Good(); g.path = 0;                    CHECK(CheckGround(g) == kNoGround);
    g = Good(); g.current = 0x50000;           CHECK(CheckGround(g) == kNotCurrent);   // InAir / Ladder / already Dead
    g = Good(); g.fsmActor = 0x11111;          CHECK(CheckGround(g) == kActorDiffers);
    g = Good(); g.kind = 597;                  CHECK(CheckGround(g) == kNotRegular);   // sub_1D6FBA0's other kinds
    g = Good(); g.t14 = false;                 CHECK(CheckGround(g) == kNoTransition);
}

TEST(deadctx_dead_slot) {
    Dead d; d.ctx = 0x60000; d.fsm = 0x70000;
    d.slot = d.fsm + 0x4C; CHECK(CheckDead(d) == 0);
    d.slot = d.fsm + 0x58; CHECK(CheckDead(d) == 0);
    d.slot = 0;            CHECK(CheckDead(d) == kBadSlot);          // vt[16] init never ran
    d.slot = d.fsm + 0x50; CHECK(CheckDead(d) == kBadSlot);
    d.fsm = 0;             CHECK(CheckDead(d) == kNoDeadFsm);
    d = Dead{};            CHECK(CheckDead(d) == kNoDeadFsm);
}

TEST(deadctx_names_distinct) {
    const int rcs[] = { kEntered, kRanNotDead, kNoGround, kNotCurrent, kActorDiffers, kNotRegular, kNoTransition, kNoDeadFsm, kBadSlot, kNoHuman };
    for (int a : rcs) {
        CHECK(Name(a)[0] != '?');
        for (int b : rcs) if (a != b) CHECK(Name(a) != Name(b));
    }
}

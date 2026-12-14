#pragma once
// DeadContext preconditions (ReplicaDieContext, 2026-12-13; docs/v2/evidence/dead-guards-2026-12-13.md "AI contexts").
// The AI-context enter/exit entry points come from Kamzik's AC4BFCommunityPatches (https://github.com/Kamzik123/
// AC4BFCommunityPatches, sdk/AC4/Scimitar/Entity/AI/AIActor.cpp: AIActor::EnterContext 0x0052DFF0, ExitCurrentContext
// 0x0052C330, GetCurrentContextID 0x0052C2E0; Human::GetContextByID 0x016F19E0); used with krys's permission and
// re-verified in IDA against AC4BFSP.exe 1.08. The engine's own Ground -> Dead switch (Die -> sub_1D6FBA0) is: clear
// fsm+0xE0 (sub_59AA90), ExitCurrentContext, write the Dead chart's entry parameter (sub_1B256F0: value 1 = state 3, its
// own death action), Ground teardown + EnterContext(19) (sub_1D659D0(fsm, 663)). We write value 0 instead: the Dead
// chart's state 1 (sub_13B5B60 -> sub_1394A50) then goes to state 2, which requests no action and has no per-frame work.
// Transition 14 is not a static list of the state: fsm+0x100 is the chart's requested-transition set (SmallArray at
// fsm+0xE0+0x20), cleared by sub_59AA90(fsm+0xE0) and filled by sub_59C660(fsm+0xE0, id). CanDie 0x01D281B0 ->
// sub_1D03E50 is what requests 14 (0x01D03EB1: push 0Eh; lea ecx,[edi+0E0h]; call sub_59C660) for path kind 2 when the
// state (path+6) is not 135 (135 asks sub_1699A20 and may request 350 instead). The engine always runs CanDie before Die
// (ReplicaDie=1's npc::Die did too: 5/5 ok in play54). The first DeadContext skipped it: rc -5 on 8 of 8 Ground bodies
// (live 2026-12-13 dg-ctx / dg-ctx-hold1). IDA SP 1.08, 2026-12-14.
// Pure: no engine calls; the reads are done by engine/npc DeadContext. Unit-tested in tests/test_deadctx.cpp.
#include <cstdint>

namespace v2::deadctx {

enum Rc : int {
    kEntered      = 1,    // the main track's context is 19 (Dead) afterwards
    kRanNotDead   = 0,    // every call ran, but the main track does not read 19
    kNoGround     = -1,   // no HumanGround at Human+0x720 (vtables differ) or no chart at HG+0xA0 / path at fsm+0x118
    kNotCurrent   = -2,   // the main track's current context is not this HumanGround (InAir, Ladder, Dead already, ...)
    kActorDiffers = -3,   // *(*fsm+4), the actor sub_1D659D0 enters with, is not this Human
    kNotRegular   = -4,   // chart path[1] != 2 (sub_1D6FBA0 only takes Die from kind 2)
    kNoTransition = -5,   // after CanDie, the requested set (fsm+0x100) still has no 14 (Die would refuse too)
    kNoDeadFsm    = -6,   // GetContextByID(19) gave no context, or its chart (ctx+0x14) is not allocated
    kBadSlot      = -7,   // the chart's parameter slot pointer (dfsm+0x64) is neither dfsm+0x4C nor dfsm+0x58
    kNoHuman      = -8,
    kFightState   = -9,   // path kind 2, state 135: CanDie would ask the fight (sub_1699A20) and may request 350, not 14
    kCannotDie    = -10,  // CanDie (0x01D281B0) answered false
};

// Read before any engine call (stage 1).
struct Ground {
    uintptr_t human = 0, ground = 0, fsm = 0, path = 0;
    uintptr_t current = 0;     // *(Human + 8 + 48 * mainTrack + 0x14), mainTrack = *(u8*)(Human+0x100)
    uintptr_t fsmActor = 0;    // *(*(fsm) + 4)
    uint16_t  kind = 0;        // *(u16*)(path + 2)
    uint16_t  state = 0;       // *(u16*)(path + 6), sub_1D03E50 / sub_1D6FBA0 compare it with 135
};
inline int CheckGround(const Ground& g) {
    if (!g.human) return kNoHuman;
    if (!g.ground || !g.fsm || !g.path) return kNoGround;
    if (g.current != g.ground) return kNotCurrent;
    if (g.fsmActor != g.human) return kActorDiffers;
    if (g.kind != 2) return kNotRegular;
    if (g.state == 135) return kFightState;
    return 0;   // go on to stage 2
}

// After CanDie (stage 3), still before any state change: CanDie only adds 14 to the requested set.
inline int CheckRequested(bool canDie, bool t14) {
    if (!canDie) return kCannotDie;
    if (!t14) return kNoTransition;
    return 0;
}

// Read after GetContextByID(19) (stage 2), still before any state change.
struct Dead { uintptr_t ctx = 0, fsm = 0, slot = 0; };
inline int CheckDead(const Dead& d) {
    if (!d.ctx || !d.fsm) return kNoDeadFsm;
    if (d.slot != d.fsm + 0x4C && d.slot != d.fsm + 0x58) return kBadSlot;
    return 0;
}

inline const char* Name(int rc) {
    switch (rc) {
        case kEntered: return "entered";
        case kRanNotDead: return "ran, not Dead";
        case kNoGround: return "no Ground chart";
        case kNotCurrent: return "not in the Ground context";
        case kActorDiffers: return "chart actor differs";
        case kNotRegular: return "chart not in a regular state";
        case kNoTransition: return "no Die transition";
        case kNoDeadFsm: return "no Dead chart";
        case kBadSlot: return "Dead chart slot unreadable";
        case kNoHuman: return "no Human";
        case kFightState: return "fight state 135";
        case kCannotDie: return "CanDie refused";
        default: return "?";
    }
}

}  // namespace v2::deadctx

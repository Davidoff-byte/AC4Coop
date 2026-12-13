#pragma once
// DeadContext preconditions (ReplicaDieContext, 2026-12-13; docs/v2/evidence/dead-guards-2026-12-13.md "AI contexts").
// The AI-context enter/exit entry points come from Kamzik's AC4BFCommunityPatches (https://github.com/Kamzik123/
// AC4BFCommunityPatches, sdk/AC4/Scimitar/Entity/AI/AIActor.cpp: AIActor::EnterContext 0x0052DFF0, ExitCurrentContext
// 0x0052C330, GetCurrentContextID 0x0052C2E0; Human::GetContextByID 0x016F19E0); used with krys's permission and
// re-verified in IDA against AC4BFSP.exe 1.08. The engine's own Ground -> Dead switch (Die -> sub_1D6FBA0) is: clear
// fsm+0xE0 (sub_59AA90), ExitCurrentContext, write the Dead chart's entry parameter (sub_1B256F0: value 1 = state 3, its
// own death action), Ground teardown + EnterContext(19) (sub_1D659D0(fsm, 663)). We write value 0 instead: the Dead
// chart's state 1 (sub_13B5B60 -> sub_1394A50) then goes to state 2, which requests no action and has no per-frame work.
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
    kNoTransition = -5,   // the current state's transition list (fsm+0x100) has no 14 (Die would refuse too)
    kNoDeadFsm    = -6,   // GetContextByID(19) gave no context, or its chart (ctx+0x14) is not allocated
    kBadSlot      = -7,   // the chart's parameter slot pointer (dfsm+0x64) is neither dfsm+0x4C nor dfsm+0x58
    kNoHuman      = -8,
};

// Read before any engine call (stage 1).
struct Ground {
    uintptr_t human = 0, ground = 0, fsm = 0, path = 0;
    uintptr_t current = 0;     // *(Human + 8 + 48 * mainTrack + 0x14), mainTrack = *(u8*)(Human+0x100)
    uintptr_t fsmActor = 0;    // *(*(fsm) + 4)
    uint16_t  kind = 0;        // *(u16*)(path + 2)
    bool      t14 = false;     // sub_15DFE50(fsm + 0x100, 14)
};
inline int CheckGround(const Ground& g) {
    if (!g.human) return kNoHuman;
    if (!g.ground || !g.fsm || !g.path) return kNoGround;
    if (g.current != g.ground) return kNotCurrent;
    if (g.fsmActor != g.human) return kActorDiffers;
    if (g.kind != 2) return kNotRegular;
    if (!g.t14) return kNoTransition;
    return 0;   // go on to stage 2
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
        default: return "?";
    }
}

}  // namespace v2::deadctx

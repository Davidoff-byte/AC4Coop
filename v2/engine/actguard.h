#pragma once
// Engine layer: [Coop] ActionNullGuard (crash 0x00681AED, dry run try 3 arm f8 2026-12-05, host, ~87 s after the guest joined
// while the owner played the guest: `mov eax, [ecx]` with ecx = [esi+0x114] = 0 on a worker thread's Human update).
// AnimNode_Dispatch 0x00681980 (thiscall(node, a1, a2, a3)) switches on word [node+0xFC] & 7 at 0x00681AC9 (IDA 2026-12-09,
// re-read; the 2026-12-05 note had states 3 and 4 always reach +0x118, they do not). v = word [ebp-4] (0x00681A0C..22):
//   states 1/6 (0x00681AE7): [+0x114] vt +0x1C, then [+0x118] vt +0x8C (0x00681B61), no null test on either;
//   state 2 (0x00681AFE): [+0x114] only when v != 0 and it is non-null (tested); [+0x118] always (0x00681B61);
//   state 3 (0x00681B23): [+0x114] always; [+0x118] only when v != 0 (0x00681B3B);
//   state 4 (0x00681B3F): nothing when v == 0 (0x00681B44); else both, untested;
//   states 0, 5, 7: the default case (0x00681B75), which tests both.
// v1 had per-site guards for the same derefs (src/deref_guard.cpp, the action-lane crash family 0x006797DC / 0x00681AED /
// 0x00681B29 / 0x00681B67, dumps 2026-10-23..25).
// The guard: a JmpDetour on the switch's load (0x00681AC9, `0F B7 86 FC 00 00 00`) asks Decide (pure reads, atomics). A skipped
// node goes to the default case with edi = [ebp+0x10] (the instruction 0x00681AD0 the switch skips to); every case and the
// default reload ecx / edx before use, so the stub may clobber them. Mode 1 (since 2026-12-05): skip when [+0x118] is null,
// or [+0x114] null outside state 2: that also skips nodes that would not crash (states 0/5/7, state 3 or 4 with v == 0,
// and in state 3 with v == 0 it drops a safe +0x114 call). Mode 2 (2026-12-09, UNVERIFIED live): skip only when the switch
// would dereference a null. Both modes count the would-crash nodes by state (Counts).
// UNVERIFIED: which body's node it was (the guest's puppet aiming is the lead: bug 2); the skipped frame's look.
#include <cstdint>

namespace v2::engine::actguard {
struct Counts { uint32_t skipped, wouldCrash, byState[8]; };
bool     Install(int mode);   // init thread; mode 1 or 2 ([Coop] ActionNullGuard)
uint32_t Hits();              // nodes sent to the default case since start (any thread)
Counts   Get();
}

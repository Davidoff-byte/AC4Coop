#pragma once
// Engine layer: [Coop] ActionNullGuard (crash 0x00681AED, dry run try 3 arm f8 2026-12-05, host, ~87 s after the guest joined
// while the owner played the guest: `mov eax, [ecx]` with ecx = [esi+0x114] = 0 on a worker thread's Human update).
// AnimNode_Dispatch 0x00681980 (thiscall(node, a1, a2, a3), IDA 2026-12-05) switches on word [node+0xFC] & 7 at 0x00681AC9:
//   states 1/6 (0x00681AE7), 3 (0x00681B23) and 4 (0x00681B49) call [node+0x114]'s vtable +0x1C without a null test; state 2
//   (0x00681B05) tests it; states 1-4 and 6 then call [node+0x118]'s vtable +0x8C (0x00681B61) without one; the default
//   case (0x00681B75: states 0, 5, 7) tests both. v1 had per-site guards for the same derefs (src/deref_guard.cpp, the
//   action-lane crash family 0x006797DC / 0x00681AED / 0x00681B29 / 0x00681B67, dumps 2026-10-23..25).
// The guard: a JmpDetour on the switch's load (0x00681AC9, `0F B7 86 FC 00 00 00`): a node with [+0x118] null, or [+0x114]
// null outside state 2, goes to the default case (with edi = [ebp+0x10], the instruction 0x00681AD0 the switch skips to),
// the engine's own null-safe path. Every other node runs the original code. UNVERIFIED: which body's node it was (the
// guest's puppet aiming is the lead: bug 2); the skipped frame's look.
#include <cstdint>

namespace v2::engine::actguard {
bool     Install();   // init thread
uint32_t Hits();      // nodes sent to the default case since start (any thread)
}

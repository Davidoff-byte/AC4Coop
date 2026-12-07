#pragma once
// Engine layer: the perception sight-check owner guard (port of v1 [Coop] SenseOwnerGuard, src/sense_guard.cpp, default 1
// in v1 since 2026-11-16 after three WER dumps; it fired twice live and the copy survived).
// Crash (v1 x3; v2 S-combat run 5, 2026-11-29, host crashctx 29268_1): eip 0x0188F054 `mov ecx,[esi+9Ch]` with esi = 0,
// through 0x010390D8 in sub_1039070, which passes the perception object's owner *(this+0x78) to sub_188F030 unchecked.
// The one gate before those calls is sub_101CAA0(this, target) (thiscall, retn 4, al = bool; one caller 0x010390B0);
// false takes sub_1039070's own "not applicable" path. Guard: at its entry, when *(this+0x78) is not a plausible object
// (outside [0x10000, 0x7FFF0000), unreadable, or its first dword outside .idata+.rdata [0x01E3A000, 0x02743000), IDA
// segments 2026-11-29), return false; valid owners run the original unchanged. Prologue 0x0101CAA0: 55 8B EC 53 57
// (IDA 2026-11-29). Why the owner is null is NOT established (UNVERIFIED: a perception object outliving its entity).
#include <cstdint>

namespace v2::engine::sense {

bool     InstallOwnerGuard();   // init thread
bool     InstallOwnerRecheck(); // init thread: [Coop] SightOwnerRecheck (0x010390CB)
uint32_t RecheckHits();         // owners refused at the re-read (any thread)
uint32_t Skipped();             // sight checks refused so far (any thread)
uint32_t LastBadOwner();        // the last refused owner value

// v1 NavNullGuard (src/puppet_stim.cpp:215-246; S-combat run 15 host crash 0x01780657 `cmp [edi+0Ch],edx` with edi = 0,
// the conflict starter sub_1625330 on the stack). sub_1780610 (CSrvNavigation, thiscall, retn 10h), IDA 2026-11-29:
// 0x01780647 `8B 8E 84 00 00 00 mov ecx,[esi+84h]`, then `mov edi,[ecx+14h]` and the faulting read. At 0x01780647 the
// frame holds the pushed ebp and esi, as at the function's own early exit 0x01780640 (xor al,al / pop esi / pop ebp /
// retn 10h), which the guard takes when [esi+84h] or its +0x14 is null. Pure reads (R3).
bool     InstallNavNullGuard();   // init thread
uint32_t NavNullHits();           // early exits taken (any thread)

}  // namespace v2::engine::sense

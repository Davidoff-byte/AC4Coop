#pragma once
// Engine layer: blowpipe dart effects on a body ([Coop] DartObserve; docs/v2/design/customization-relay.md). IDA on
// AC4BFSP.exe 2026-12-13 (every address read there):
//  - BerserkParams (vt 0x0270B1F8) slot 9 = sub_1986CC0, SleepParams (vt 0x026F0988) slot 9 = sub_1763900: the reaction
//    table's "apply" for the two dart effects. Each is thiscall(params, int body, int ctx), retn 8 (0x01986D60 /
//    0x017639A0), prologue `55 8B EC 83 7D 08 00` (push ebp; mov ebp,esp; cmp dword [ebp+8],0). It allocates the
//    behaviour (CLBerserk vt 0x0270DA10, 0xE0, ctor sub_19B8C60 / CLSleep vt 0x02710328, 0x90, ctor sub_19E4DD0), copies
//    the params' handle (+0x44 -> CLBerserk +0x70 / +0x60 -> CLSleep +0x5C) and attaches it with sub_197D230(params, body,
//    behaviour, ctx, 1): the same shape as the smoke daze (sub_163E5E0, engine/smoke), where a2 is the affected body and
//    the handle at [ctx + 8] the source (smoke run 2).
//  - UNVERIFIED: that a dart hit (and only a dart hit) reaches these two; that [ctx + 8] is the dart or the shooter here.
//    The hooks are observe-only: they call the original first and record what it was given.
//  - Rope dart: no reaction class found (class map names with rope / hang / tool / gadget read; ThrowRopeDartEvent string
//    0x026B6C80). UNPROVEN, not negative.
#include <cstdint>

namespace v2::engine::darts {

enum Kind : uint8_t { kBerserk = 1, kSleep = 2 };
struct Hit { uint8_t kind; uint8_t applied; void* body; void* source; void* params; uint64_t us; };

// PoisonDartEvent (vt 0x026F39B8, 0x10 bytes) is built only by the class factory (registration 0x029F8808 -> placement
// ctor sub_1797D50, cdecl(void* mem), `5E 5D C3`; prologue `55 8B EC 56 8B 75 08 8B CE` before a relative call). An
// observe-only hook counts the builds and keeps the return address of the last one (the factory or its caller: the
// poster is the lead for the projectile spawn, UNVERIFIED).
struct EventStats { uint32_t poisonDart; uintptr_t lastCaller; };
EventStats Events();

bool InstallWatch();                    // init thread: both observe-only hooks (either may be refused: prologue differs)
int  Drain(Hit* out, int cap);          // tick: the applies since the last drain, oldest first

}  // namespace v2::engine::darts

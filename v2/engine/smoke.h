#pragma once
// Engine layer: smoke bombs (2026-12-05, the owner's bug 5 "smoke bombs do not sync"). Read in IDA (AC4BFSP.exe) 2026-12-05:
//   SmokeBomb_Spawn = 0x01462DB0, cdecl(Entity* thrower, __m128* targetPos) -> Entity* (0 = none). The callers clean the stack
//   (`add esp, 8` at 0x01D8D4EF). It instantiates the template at *(dword_4DE6D48 + 0x540) (sub_527BA0), casts a ray down
//   around targetPos in the thrower's world (thrower + 0x5C; sub_630600) to find the ground, places the new entity there
//   (sub_431490) and adds it to that world (sub_5A8A80). `movaps xmm0, [ecx]` at 0x01462E06: targetPos must be 16-aligned.
//   Its three callers are the human throw states (0x01AA03B0, 0x01CE6770, 0x01D8D4D0): spawn, then on success GADGET_USED
//   "Tool" (0x011C9AD0), a stat (0x0151A740), NPCThrowSmokeBombEvent for the thrower (0x01457250) and 0x016EB7D0(64).
//   Prologue `53 8B DC 83 EC 08` (push ebx; mov ebx, esp; sub esp, 8): whole, position-independent instructions.
//   UNVERIFIED: that the spawned entity alone dazes the NPCs near it (CLDazedBySmoke 0x0271C278 is built by sub_163E5E0,
//   vtable slot 0x026DDB8C); S-smoke measures it on the copy that did not throw.
#include <cstdint>

namespace v2::engine::smoke {

struct Throw { void* thrower; float pos[3]; void* smoke; uint64_t us; };

bool InstallWatch();                    // init thread: an observe-only function hook on 0x01462DB0
int  Drain(Throw* out, int cap);        // tick: the spawns since the last drain, oldest first (ours are not listed)
// Tick: spawn a smoke bomb at pos in `worldOf`'s world (an entity: its +0x5C is the world). Our own call is not listed by Drain.
void* Spawn(void* worldOf, const float pos[3]);
uint32_t Spawned();                     // native spawns seen since start (any thread)

// The daze: sub_163E5E0 (thiscall(handler, a2, a3), retn 8; prologue `55 8B EC 83 EC 08`), a reaction table slot (0x026DDB8C)
// that builds a CLDazedBySmoke (sub_1B111D0, 0xD0 bytes) and attaches it (sub_197D230(handler, a2, behaviour, a3): the
// behaviour goes through `a3 + 8`, sub_1322AA0 / B00 / C00). The dazed body is a2 (sub_6F5F70 reads its +0xE8 -> +0x1C;
// sub_197D230 refuses without it), and the handle at [a3 + 8] (resolved at 0x0163E6C0) is the smoke. Live, S-smoke run 2
// (host 9320, 2026-12-09): [a3 + 8] was the replayed smoke itself on every daze (42356C40, 4242F510, 4043F0F0) and a2 two
// bodies per throw, one of them 3D7FFEE0 = the host's guard 00000016 (owner). Earlier reads, both wrong: [handler + 0x60]
// (run 1: FEAB5F7C on all 9 dazes) and [a3 + 8] as the victim (run 2). Observe-only, for the S-smoke oracle.
struct Daze { void* victim; void* source; uint64_t us; };   // source: the smoke entity
bool InstallDazeWatch();                // init thread
int  DrainDazes(Daze* out, int cap);    // tick

}  // namespace v2::engine::smoke

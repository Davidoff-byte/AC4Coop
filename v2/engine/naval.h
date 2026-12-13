#pragma once
// Engine layer: naval rules that assume one player (sync/ships, [Coop] Naval; docs/v2/design/phase5-naval.md).
// IDA, AC4BFSP.exe:
//  - A crippled AI ship (health state 95, Incapacitated) runs sub_1205280 (state handler, ctx+0xC = its GcLShip). It
//    sinks the ship (sub_A014A0(gcl, *(u16*)0x04DEADE0, 0), thiscall, retn 8: the call rel32 at 0x01205379, after
//    push 0 / push edx / mov ecx,esi at 0x01205374) when the ship is more than 1000 m (x, y) from the local player's ship
//    (sub_105B470(gcl+0x570)). With two players, a ship crippled near the partner but far from us would sink on our copy.
//  - KeepCrippled re-targets that call: the sink is skipped while any partner's ship (its ghost here) is within 1000 m
//    of the crippled ship; otherwise the original post runs. Any thread: atomics and pure reads only.
#include <cstdint>

namespace v2::engine::naval {

bool InstallKeepCrippled();
void SetPartnerShip(int slot, void* ent);   // slot 0..3 (the peer id); null clears

// ---- [Coop] Boarding (sync/ships; docs/v2/design/phase5-naval.md) ---------------------------------------------------
// A GcLShip's statechart: GcLShip+0x40 points to its active-state bitmap (u32 words; state idx -> word idx >> 5, bit
// idx & 31). The idx of a state is its descriptor's u16 at +0x42 (sub_121F3B0, vt slot +0x198: idx 95 via the pointer
// at 0x028E9720). Static descriptors and their idx (checked at Init): 91 Normal 0x028E9568, 93 Sunk 0x028E95B8, 94
// Sinking 0x028E9618, 95 Incapacitated (crippled, boardable) 0x028E96D0, 48 / 49 the boarding sub-chart's idle / boarded
// children (0x028EA4C8 / 0x028EA470; parent 50 0x028EA528). The NavalOrderEvent handler sub_122DF00 posts the target's
// 48 -> 49 (*0x04DEAE0C) at BoardingPhase (order 7) and 49 -> 48 (*0x04DEAE04) at BoardingOver (order 12), then on the
// target by outcome (+0x98): 4 sinks it (*0x04DEADE0), 1 / 2 / 8 release its spawning request (despawn).
enum : uint32_t { kNormal = 1, kSunk = 2, kSinking = 4, kCrippled = 8, kBoarded = 16 };
bool     InitStates();                    // checks the descriptors' idx once; false: the state reads stay off
uint32_t States(void* gcl, void* ent);    // the flags above, 0 when unread (checked: vtable, +0xA4 == ent). Pure reads.
// Game tick only:
bool PostSink(void* gcl, void* ent);      // sub_A014A0(gcl, *(u32*)0x04DEADE0, 0): the event a sink outcome posts
bool PostCripple(void* gcl, void* ent);   // sub_A014A0(gcl, *(u32*)0x04DEAD5C, 0): the hull setter's cripple post (0x1225C33)
bool PostBoard(void* gcl, void* ent, bool on);   // DevTools: *0x04DEAE0C (48 -> 49) / *0x04DEAE04 (49 -> 48)
// The BoardingOver despawn (0x0122E28B..0x0122E2B0): w = *(ent+0xE8), m = *(w+0x60); req = sub_48C770(m, ent) (thiscall,
// retn 4); if (req) sub_79BA20(req) (thiscall: the request's unspawn, state 4).
bool Despawn(void* ent);

// ---- crash 0x00539D6E (4b-2 run 5, S-board run 2): the faulting NPC behaviour (sub_13F81A0 state 2 -> sub_13EE7A0) uses
// a prop child's animation component cached at +0xB0 by sub_13EE710 and never refreshed; both crashes followed one of
// our ship::Remove calls on a replay hull. Hypothesis (UNVERIFIED): World::RemoveEntity takes the hull and leaves its
// crew, whose prop cache then dangles. RemoveHull removes a ship we built, through its spawning request's release
// (Despawn: the engine's own unspawn, which may take the crew too) when byRequest, else ship::Remove, and probes the
// bodies within 30 m before and 3 s after (ProbeTick logs it). Game tick only.
void RemoveHull(void* ent, bool byRequest, const char* why, uint64_t nowUs);
void ProbeTick(uint64_t nowUs);

// ---- crash 0x01A64ADA (S-sea-aboard run 1, S-ship-remove arm 0, 3 v1 records): a ship's navigation graph signal
// handler 0x01A64AD0 (thiscall, no stack args, returns 0: push esi; mov esi,ecx; push edi; mov edi,[esi+0ECh]; mov
// eax,[edi] faults) runs from the GcLShip activation (sub_122D7E0 -> vfunc +0x148) before the SSrvNavigation's +0xEC is
// set (a ship activated without its navigation step; both v2 cases on the guest right after its ship replay fired).
// [Coop] NavNullGuard: a detour returns 0 there when +0xEC is null (the handler's own skip result). Any thread.
bool     InstallNavNullGuard();
uint32_t NavNullTaken();
// ---- crash 0x00539D6E: sub_13EE7A0 (thiscall, no args; first instruction cmp dword [ecx+88h],4) releases a prop when
// its state is 4, through the component sub_13EE710 caches at +0xB0 and never refreshes. [Coop] PropCacheGuard: the
// cache is cleared before each state-4 call, so the engine resolves it again (handle +0x90 -> child tagged 26 ->
// component; null when that entity is gone, and the release is then skipped). UNVERIFIED that the cache is the fault.
bool     InstallPropCacheGuard();
uint32_t PropCacheCleared();

}  // namespace v2::engine::naval

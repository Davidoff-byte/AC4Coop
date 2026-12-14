#pragma once
// The game tick (ARCHITECTURE.md s3, R1): the local player's Human update, hooked at 0x016FAACD (esi = the Human being
// updated). All engine writes happen here, from modules registered in a fixed order, with no SEH around them (R2).
// Other Humans' updates are offered to own-update handlers (a module may write only the Human it is given).
#include <cstdint>

namespace v2::tick {

using TickFn      = void (*)(void* playerHuman, uint64_t nowUs);
using OwnUpdateFn = void (*)(void* human);
using CmdFn       = void (*)(const void* args);

bool Install();                                              // init: the Human update detour (HookManager)
void Register(const char* name, int order, TickFn fn);       // init only; lower order runs first
void RegisterOwnUpdate(const char* name, OwnUpdateFn fn);    // init only
void Ready();                                                // init: after the last Register*; the hook runs nothing before
// Any thread: run fn(args) at the start of the next tick, in post order. args (<= 56 bytes) are copied.
bool Post(CmdFn fn, const void* args, uint32_t size);

bool     InWorld();                // the last tick saw a world with a player (lock-free)
// Any thread: bumped each time the tick leaves the world (a load, or a checkpoint reload after the player's death). A
// reload frees every body in the world, ours included (S-combat runs 2-7, 2026-11-29: the host's player killed, a new
// player Human, and the guest's body never updated again), so a module drops every engine pointer it took in an older
// generation without calling the engine on it. Own-update handlers do not run while out of the world.
uint32_t WorldGen();
uint32_t PlayerSwaps();   // [Coop] SwapKeepsWorld: player Humans replaced in the same World so far
void*    PlayerHuman();            // the Human of the last tick (any thread; may be stale)
uint64_t TickCount();
// [Coop] AnimalRelay: also offer AnimalActor updates to the own-update handlers (the handler gets the AnimalActor, the
// object AIEntityHelper::GetHuman returns for an animal: UNVERIFIED live). AnimalActor (vt 0x0272CAF0) slot 14 at
// 0x0272CB28 = sub_1C9B7D0, its update: IDA 2026-12-13, sub_1C9B7D0 and the Human update sub_16FA7D0 (the hook site above)
// are the only two code callers of the base update sub_52DF80. Init only; a vtable slot swap (HookManager PointerSlot).
bool InstallAnimalUpdate();
uint32_t AnimalUpdates();
// [Coop] CoopClasses (engine/coopclass.h): the own-update handlers of an adopted body run from its co-op class update
// instead of the shared Human update detour / AnimalActor slot. Init only, after coopclass::Gate.
void InstallCoopClasses();
void SetAnimalPre(OwnUpdateFn fn);   // init only: runs before the own-update handlers in every AnimalActor update   // AnimalActor updates seen by the thunk since boot (diagnostic)

}  // namespace v2::tick

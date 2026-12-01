#pragma once
// Engine layer: ship broadside fire ([Coop] PeerShipFire; static map 2026-12-01, IDA):
// - Every broadside goes through the fire signal sub_18FC890 (thiscall int* statechart, side, 5, 2, force, flag, int* out;
//   retn 18h): the player's naval controller sub_1962290 calls it with side = the ship's vfunc 140 (its aim side), the
//   GcLShip NavalOrderEvent handler sub_122DF00 (case 0) with the order's side. The statechart is the ship entity's
//   *(*(ent+0xE8)+0x1C) (sub_6F5F70, a raw read).
// - The detour notes each call whose statechart is our own Jackdaw's (a shot to relay) or a watched ghost's (the ghost
//   fired); raw reads and a locked ring only (it runs on whatever thread fires).
// - Fire: the engine's scripted fire order sub_11D4A50 (cdecl GcLShip*, side, char force), as ambient ship fire uses it.
// UNVERIFIED live: the side numbering (0-3) across the player path and the order path, and that an engine-built ghost
// Jackdaw has cannons to fire.
#include <cstdint>

namespace v2::engine::shipfire {

struct Shot { int32_t side = 0, kind = 0, mode = 0, force = 0, flag = 0; };
struct Stats { uint32_t calls, own, ghost, dropped; };

bool Install();                                  // init (HookManager)
void SetOwn(void* shipEnt);                      // game tick: our Jackdaw (null: none)
void SetGhost(int slot, void* shipEnt);          // game tick: a partner's ghost to watch (null: none), slot 0-3
bool TakeShot(Shot* out);                        // game tick: our own broadsides, oldest first
uint32_t GhostFired(int slot);                   // fire signals seen on that ghost so far
bool Fire(void* shipEnt, int side, int force);   // game tick: the scripted fire order on that ship (false: no GcLShip)
Stats GetStats();

}  // namespace v2::engine::shipfire

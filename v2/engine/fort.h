#pragma once
// Engine layer: naval fort towers ([Coop] Forts, sync/forts; docs/v2/design/phase5-naval.md 5c). IDA, AC4BFSP.exe:
//  - A cannon hit on a tower (the shot routine sub_122B2C0, 0x0122B682..0x0122B732): t = sub_1092CD0(hitEnt, 0) (cdecl,
//    a GcLNavalTowerACGA), ev = sub_1082950() (a pooled NavalFortEvent, vt 0x026B52AC, 0x60 bytes), sub_1250230(ev,
//    *(t+0x174)+0xC8) (+0x38 TowerEntity), sub_11AFCF0(ev, shooterEnt+0xC8) (+0x34 Attacker; each thiscall, one arg),
//    +0x40 = 3 (DamageTower), +0x10 the impact (Vec4), +0x20 the direction, +0x58 a byte flag, +0x54 the ammo, +0x4C the
//    damage; sub_649FE0(ev, sub_128C890()) posts it on the bus (thiscall, one arg).
//  - The tower's handler sub_17FA3D0 (thiscall: ctx+0xC = the tower; the event; prologue 53 8B DC 83 EC 08) takes it when
//    the event's tower is its own (*(tower+0x174)); type 3 goes through the modifiers and sub_17E5DF0 (health float
//    +0x16C; settings through the weak pointer +0x138: max +0xCC, min +0xD0); at the minimum the tower's statechart goes
//    Disabled (state 6), and the fort's manager (sub_1BA0500) marks the fort destroyed when all are.
// The handler detour captures our own hits (attacker = our Jackdaw) for the partner, and notes the towers it sees; the
// replay posts the same event on the partner's copy with its ghost of our Jackdaw as the attacker.
#include <cstdint>

namespace v2::engine::fort {

struct TowerHit { float towerPos[3], pos[3], dir[3]; float damage; uint32_t ammo, volley; uint8_t flag; };

bool  Install();                       // init: the tower handler detour
void  SetSelf(void* shipEnt);          // our own Jackdaw entity
bool  TakeHit(TowerHit* h);            // game tick: a hit of ours, captured
struct Stats { uint32_t handled, captured, dropped; };
Stats GetStats();
// Game tick: the tower at h.towerPos (an entity within 4 m whose sub_1092CD0 tower has it at +0x174) gets the engine's
// own DamageTower event with `attacker` as its Attacker. *health: the tower's health before (-1 unread).
bool  Replay(const TowerHit& h, void* attacker, float* health);
float Health(void* tower, float* maxHealth);   // -1 when unread
int   KnownTowers(void** out, int cap);        // towers the handler saw (newest first; DevTools test)
void* TowerEntity(void* tower);                // *(tower+0x174), null when unread
bool  Post(void* towerEnt, void* attacker, const TowerHit& h);   // game tick: the engine's own event (DevTools test)

}  // namespace v2::engine::fort

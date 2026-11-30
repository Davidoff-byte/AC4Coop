#pragma once
// Engine layer: ship-vs-ship hits between the two players ([Coop] PvpShips; sync/peership). IDA, AC4BFSP.exe:
//  - A cannon hit on a ship is a queued ShipDamageEvent (vtable 0x026A21DC, size 0x160; pooled by sub_11D0E00, cdecl, no
//    args) handled by sub_12295A0 (thiscall: ctx with the victim GcLShip at +0xC, the event; retn 4; prologue
//    55 8B EC 83 EC 20; its early out leaves eax as scratch, so the dispatcher ignores the result). Event fields
//    (cidump): +0x10 ImpactPosition, +0x20 ImpactDirection, +0x30 ImpactNormal (Vec4), +0x40 OverriddenDamageToHull with
//    +0x154 UseOverriddenDamageValue, +0x4C CollidedType, +0x50 AmmoType, +0x54 DamageModifier, +0x58 CrewSide,
//    +0x5C VolleyID, +0x60 TargetShip / +0x64 IntendedTarget / +0x68 DamageSourceEntity (handle cells), +0x155
//    SwivelSwaySuccess, +0x157 ForcedDamage. It ends in sub_1220C30 (the GcLShip damage: hull, events, the post-hit
//    "Don't shoot your ally" message for an allied victim, which never blocks firing).
//  - The engine builds one the way sub_1228720 does (0x1228A4F..0x1228AF9): e = sub_11D0E00(); sub_159B1E0(e, &ent+0xC8)
//    -> +0x60; sub_1CE8600 -> +0x64; sub_13242F0 -> +0x68 (each thiscall, retn 4, a refcounted handle cell); the fields;
//    sub_64A020(e, targetEnt) (thiscall on the event, retn 4) queues it.
//  - Hull: GcLShip +0xD0 (vtable slot 0x1B4 getter 0x121F1A0 = fld [ecx+0D0h]), +0xB4 the max (slot 0x130 0x121F2F0),
//    +0x520 the previous value sub_1225A10 copies from +0xD0 at its end (0x1225D1D..0x1225D24).
// The partner's ghost on our copy takes no local damage (its hull is the owner's, streamed); our own hits on it are
// captured and relayed; the owner's copy replays them on its own ship as a normal event (its gates, armour, HUD).
#include <cstdint>

namespace v2::engine::pvp {

struct Hit {
    float    pos[3], dir[3], normal[3];
    uint8_t  collided, ammo, crewSide, flags;   // flags: 1 SwivelSwaySuccess (+0x155), 2 ForcedDamage (+0x157)
    float    modifier;
    uint32_t volley;
};

bool Install();                                  // init: the hit handler detour
void SetGhost(int slot, void* gcl);              // slot 0..3: a partner's ghost GcLShip (null clears)
void SetSelf(void* shipEnt);                     // our own Jackdaw entity (only its hits are relayed)
bool TakeHit(int* slot, Hit* h);                 // game tick: a hit of ours on a ghost
struct Stats { uint32_t ghostEvents, captured, dropped; };
Stats GetStats();
bool  Apply(void* ownShipEnt, void* attackerEnt, const Hit& h);   // game tick: queue the engine's own event on our ship
float Hull(void* gcl, float* maxHull);           // -1 when unread
void  SetHull(void* gcl, float hp);              // raw +0xD0 / +0x520, no events (the ghost mirror)

}  // namespace v2::engine::pvp

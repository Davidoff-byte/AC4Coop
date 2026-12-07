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
//  - The handler's base damage (0x122974E..0x1229837): +0x154 set -> +0x40; +0x156 set -> the event's own 0xE4-byte ammo
//    block at +0x70, field +0x48 (= evt+0xB8); else the attacker entity's weapon lookups (sub_1092CD0 / sub_11D9220 /
//    sub_1038330 / the ammo table, 0x1229775..0x122982B). Then x DamageModifier x sub_1207F10 (thiscall on the victim,
//    the attacker's faction multiplier), the victim's armour by AmmoType (sub_10D79F0), and sub_1220C30.
//    Ctor sub_120ADE0 defaults: +0x4C 7, +0x50 0, +0x54 1.0, +0x58 -1, +0x154..+0x157 0.
// The partner's ghost on our copy takes no local damage (its hull is the owner's, streamed); our own hits on it are
// captured and relayed; the owner's copy replays them on its own ship as a normal event (its gates, armour, HUD).
// A +0x156 hit is relayed as an override with its block's base (the block itself does not fit the event channel); a hit
// with neither flag takes its base on the owner's copy from our ghost there (UNVERIFIED that it equals ours).
#include <cstdint>

namespace v2::engine::pvp {

struct Hit {
    float    pos[3], dir[3], normal[3];
    uint8_t  collided, ammo, flags;   // flags: 1 SwivelSwaySuccess (+0x155), 2 ForcedDamage (+0x157), 4 override (+0x154)
    int8_t   crewSide;                // +0x58 (ctor default -1)
    float    modifier;
    float    damage;                  // +0x40, used with flag 4
    uint32_t volley;
};

bool Install();                                  // init: the hit handler detour
void SetGhost(int slot, void* gcl);              // slot 0..3: a partner's ghost GcLShip (null clears)
void SetSelf(void* shipEnt);                     // our own Jackdaw entity (only its hits are relayed)
// [Coop] PeerShipFire: drop every hit whose attacker is a registered ghost's entity (GcLShip +0xA4) unless we queued it
// (Apply): the ghost's broadsides here are for the look, their hits are the partner's copy's
void SetGhostShotDrop(bool on);
// True while the drop is on and ent is a registered ghost's ship entity (any thread: atomics + pure reads). engine/fort
// drops the ghost's tower hits by it (review 2026-12-05 S3: the partner's copy relays its real tower hits, kFortHit).
bool IsGhostShooter(uint32_t ent);
uint32_t GhostShotsDropped();
// The attacker entity of the latest hit on a ghost by anyone but us (raw, any thread; 0 = none yet): [Dev] TargetProbe.
uint32_t LastGhostAttacker();
bool TakeHit(int* slot, Hit* h);                 // game tick: a hit of ours on a ghost
struct Stats { uint32_t ghostEvents, captured, dropped; };
Stats GetStats();
bool  Apply(void* ownShipEnt, void* attackerEnt, const Hit& h, bool mine = true);   // game tick: queue the engine's own event on
// our ship. mine = false (DevTools, [Coop] SharedRewards): the event is not marked as ours, so the detour treats it as a
// real hit (a bound hull's hit by our Jackdaw is captured and relayed, not applied here)
float Hull(void* gcl, float* maxHull);           // -1 when unread
void  SetHull(void* gcl, float hp);              // raw +0xD0 / +0x520, no events (the ghost mirror)
void  SetPvp(bool on);                           // our hits on a ghost are captured for TakeHit ([Coop] PvpShips)

// ---- [Coop] Naval (sync/ships): the host owns its AI ships' hulls; the guest's bound hulls are their replicas --------
// The same detour: an event on a bound hull (guest) runs nothing locally; our own hit on one goes to the host (kind 1).
// An AI ship's hit on a ghost (host) runs nothing locally and goes to the ghost's owner (kind 2). With HostCovers set
// (guest: the host has our ghost), a bound hull's local hit on our own Jackdaw is dropped: the host's AI ship hits our
// ghost there and that hit comes back as kind 2. Any thread: atomics only.
constexpr int kSlots = 96;
void SetAi(int slot, void* ent, uint32_t netId);                    // host: a streamed AI ship (null clears)
void SetReplica(int slot, void* gcl, void* ent, uint32_t netId);    // guest: a bound hull (null clears)
void SetSelfGcl(void* gcl);                                         // our own Jackdaw's GcLShip
void SetHostCovers(bool on);
bool InstallOnce();                                                 // Install() once for either feature
struct NavalHit { uint8_t kind; int slot; uint32_t netId; Hit h; };  // kind 1: slot unused, netId = the bound hull's ship;
                                                                     // kind 2: slot = the ghost's peer, netId = the AI ship
bool TakeNaval(NavalHit* out);
struct NavalStats { uint32_t replicaEvents, replicaOther, toHost, aiOnGhost, ownDropped, dropped; };
NavalStats GetNavalStats();
// A ship's hull through its own setter: GcLShip vtable 0x026A34E8 slot +0x12C = sub_12279B0 -> sub_1225A10 (thiscall, one
// float): clamps, the invulnerable bit (+0x160 & 1) and, on an AI ship, the cripple floor (+0x7C0 set, graph event
// *0x04DEAD5C) at max x settings+0x58 and the sink event (*0x04DEADE0) at <= 0; then +0xD0, sub_1220B60, hull event 6.
// Checked: vtable and +0xA4 == ent. Game tick only.
bool SetHullEngine(void* gcl, void* ent, float hp);
// [Coop] NavalMaxMirror: a ship's max hull through its own setter: slot +0x130 = sub_121F2F0 (thiscall, one float, retn 4):
// +0xB4 = max(1.0, mx) (0x0121F308), nothing else (IDA 2026-12-06). Its only engine caller found is sub_1226A70 (slot +0xC8),
// which reads the max from the ship's own data (*(*(gcl+0x60)+0x68)+8): a bound hull built from another spec has another
// max (S-rewards run 1: 10.0 vs the host's 350.0), and sub_1225A10's cripple floor is settings+0x58 x max. Game tick only.
bool SetMaxHullEngine(void* gcl, void* ent, float mx);
// [Coop] SharedRewards: the time (GetTickCount ms) of our own Jackdaw's last hit on each registered ship (the detour above
// sees every ShipDamageEvent: DamageSourceEntity +0x68 == our ship; host: a streamed AI ship, guest: a bound hull, whose
// hit is relayed). Reset when a slot gets another ship. Any thread: atomics only.
void     SetNoteHits(bool on);                         // init: record them (off: the detour records nothing)
uint32_t LocalHitAgeMs(uint32_t netId);                // 0xFFFFFFFF: no hit of ours on that ship while it was registered
#ifdef AC4COOP_DEVTOOLS
void     NoteTestHit(uint32_t netId);                  // [Dev] NavalTestHitSec: record that synthetic hit as ours (S-capture)
#endif
uint32_t NetIdOf(void* gcl, void* ent);                // host: a streamed AI ship by entity; guest: a bound hull by GcLShip
uint32_t NewestLocalHit(uint32_t* ageMs);              // the ship we hit last (0 none)
void*    AiEntity(int slot, uint32_t* netId);          // host: the streamed AI ship in a slot (null when free)
void*    ReplicaShip(int slot, void** gcl, uint32_t* netId);   // guest: the bound hull in a slot (null when free)
// Hull, max and the cripple flag (+0x7C0, set by sub_1225A10 at 0x1225C21; UNVERIFIED name) of a checked GcLShip.
bool ShipHull(void* gcl, void* ent, float* hp, float* maxHull, int* crippled);

}  // namespace v2::engine::pvp

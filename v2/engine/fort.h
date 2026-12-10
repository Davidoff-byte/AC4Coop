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
constexpr int kKnownTowers = 32;

bool  Install();                       // init: the tower handler detour
void  SetSelf(void* shipEnt);          // our own Jackdaw entity
bool  TakeHit(TowerHit* h);            // game tick: a hit of ours, captured
struct Stats { uint32_t handled, captured, dropped, ghostDropped; };   // ghostDropped: a ghost's own tower hits (S3)
Stats GetStats();
// Game tick: the tower at h.towerPos (an entity within 4 m whose sub_1092CD0 tower has it at +0x174) gets the engine's
// own DamageTower event with `attacker` as its Attacker (null: none, the damage still lands). *health: the tower's
// health before (-1 unread).
bool  Replay(const TowerHit& h, void* attacker, float* health);
float Health(void* tower, float* maxHealth, float* minHealth = nullptr);   // -1 when unread
bool  Disabled(void* tower);                   // GcLNavalTowerACGA +0x2E3 IsFortTowerDisabled (reflection, fort-fields)
int   KnownTowers(void** out, int cap);        // towers the handler or the census saw (newest first)
void* TowerEntity(void* tower);                // *(tower+0x174), null when unread
bool  Post(void* towerEnt, void* attacker, const TowerHit& h);
// [Coop] FortTowers: the engine's own tower kill, as DestroyAllTowers sub_1B94670 posts it for each runtime tower (checked
// in IDA 2026-12-10: event sub_1082950, +0x38 = the tower entity's +0xC8 handle, +0x40 = 4, posted with sub_649FE0 on
// the bus sub_128C890; nothing else set). Game tick.
bool  PostKill(void* towerEnt);
// Down: health at or below its floor (type 4 deals health - min, docs/v2/re/fort-state.md) or IsFortTowerDisabled.
// UNVERIFIED that this equals the statechart's state 6 (sub_17DE930), which sub_1BA0500 tests for FortIsDestroyed.
bool  Down(void* tower);
void* TowerAt(const float pos[3]);       // game tick: the GcLNavalTowerACGA whose entity is within 4 m of pos, or null   // game tick: the engine's own event (DevTools test)

// A fort as the census sees it. The towers belong to a FortTowerManager component (classinfo 0x02A911C0; reflection,
// ops/tools/cidump.py): +0x08 its entity (the fort's centre; LIVE scouting 2026-12-01), +0x0C FortRange, +0x2C
// RuntimeTowers (SmallArray<ObjectPtr> of GcLNavalTowerACGA, u16 count +0x32), +0x3C NumPlayerCannonballsHitFort, +0x40
// AccumulatedDamageFromPlayer, +0x60 RuntimeTargetParams (u32 target type first), +0x81 PlayerShipInFortRange, +0x83
// FortIsDestroyed. sub_1BA0500 (its Update) sets +0x83 when every runtime tower is null or in state 6 (0x01BA0541..
// 0x01BA058E). Found with GetComponentByType (0x005200C0, thiscall entity, classinfo *0x02A8BFC4 = 0x02A911C0, the
// getter sub_1B6FC30). A GcLNavalFort (classinfo 0x02A18520; sub_11D9380(e, 0), cdecl, null without one, 0x011D938A) is
// read when one exists: +0x10C TowersRemaining (sub_18A2D00 case 8 signals the fort's statechart from 1 to 0). LIVE
// (scouting 2026-12-01, the fort at (-6452.6, 797.0)): no object with the GcLNavalFort vtable 0x026FD400 existed in or
// out of the fort's range; its manager and 8 towers did.
struct FortInfo {
    void* mgr; void* ent; float pos[3]; float range; uint8_t inRange, destroyed; uint16_t towers; uint32_t target, hits; float acc;
    void* naval; uint32_t remaining;   // a GcLNavalFort on the same entity, when any (remaining: its TowersRemaining)
    int   friendly;                    // Friendly(mgr)
};
// Game tick: every world entity within `radius` m (2D) of `center`: a tower (sub_1092CD0(e, 0) with +0x174 == e) joins
// the known towers (the list is rebuilt by each census); an entity with a FortTowerManager is returned once.
// *towers: the towers seen by this scan. Returns the number of forts written.
int   Census(const float center[3], float radius, FortInfo* out, int cap, int* towers);

// ---- the land capture ([Coop] FortCapture; docs/v2/design/forts.md s6) ---------------------------------------------
// A captured fort is one whose towers spare the player: the engine's own test sub_1B84CC0 (thiscall FortTowerManager,
// returns al; 0 when the manager's target type +0x60 is 0 PlayerShip, or 2 Faction with the player's faction listed, or
// any runtime tower's +0x3B0 says so; 1 otherwise, also when the world has no player). The only writer of +0x60 besides
// the init reset (sub_1B9B230, 0x01B9B23D) is sub_1B9B3E0 (0x01B9B44D), reached only from the data action
// ActionFortTowerManager::Execute sub_17F8BF0 (vtable 0x026F79F8 slot 22 = 0x026F7A50; this+0x20 the action, 2 =
// SetTargetParamsOnActiveTowers; +0x28 the params {u32 type; SmallArray<FactionSelector> u16 count +0x32}; +0x40
// ApplyOnAllTowers; +0x41 interrupt; the manager = GetComponentByType(this->vfunc +0x4C(), FortTowerManager)).
// Nothing in the exe builds that action (its vtable's only references are its ctor 0x017EEE4A and dtor 0x017F310B): it
// comes from the fort's data, after the commander's death (forts.md s6, UNVERIFIED which data path).
struct ActionRec { void* mgr; float pos[3]; uint32_t action, ptype, pcount; uint8_t applyAll, before, after; };
bool  InstallCapture();                       // init: the Execute vtable slot
bool  TakeAction(ActionRec* r);               // game tick: an Execute seen by the slot
int   Friendly(void* mgr);                    // sub_1B84CC0: 1 spares the player, 0 not, -1 no manager
// Game tick: sub_1B9B3E0(mgr, {type, no factions}, interrupt 1) (thiscall, 12-byte params by value then the flag, retn
// 10h; it frees the params' array through sub_17EA190 -> sub_1827C60, which frees nothing for a null array, 0x01827CA1).
bool  ApplyTargetType(void* mgr, uint32_t type);

// The world map's fort icons (MapIconFort, vtable 0x026C3A88; its ctor 0x01454AE0 builds a callback object at +0x54,
// vtable 0x026CB5F8, +0x58 = the icon; MapIcon reflection: +0x04 Position, +0x20 MapIconSettingsData handle, +0x2C flag
// bits, +0x3C Key; MapIconFort +0x50 PlayerAtLocation). They exist for every fort whether or not the fort is loaded
// (scouting 2026-12-01: 11 of them), so a capture that changes the icon shows there. Found once by a scan of committed
// read-write pages on a worker thread (pure reads); each read checks the vtable again.
struct Icon { void* icon; float pos[3]; uint32_t settings, flags, key; uint8_t here; };
void  StartIconScan();                  // once; no-op after
int   Icons(Icon* out, int cap);        // the icons found (fields re-read now; an icon whose vtable changed is skipped)
void* ManagerAt(const float pos[3], float radius, float out[3]);   // game tick: the FortTowerManager whose entity is within radius

}  // namespace v2::engine::fort

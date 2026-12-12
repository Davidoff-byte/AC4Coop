#pragma once
// Engine layer: ships (phase 4a, docs/v2/design/phase4-sea.md). Ports of v1 (src/phase1.cpp), each with its receipt:
//  - the naval list: World::GetWorldComponentByType(0x00718B20) with the descriptor held at 0x028B168C (v1 4605-4613,
//    "VERIFIED live", class id AC23FDEE); entries at mgr+0x3E8 (stride 0xD0), u16 count at mgr+0x3EE; an entry is a handle
//    container: +0x00 the entity, valid only while *(i32*)(hc+8) < 0 (the engine's own h[0] & (h[2] >> 31), IDA
//    0x10968C0 in sub_1096870, v1 4639-4652);
//  - a ship entity has vtable 0x01E4A128; its class is entity+0x9C when (f & 7) == 3 and (f & 0x1F8) == 0xE8:
//    (f >> 9) & 0x3F (v1 ReadShipClass 1324 == sub_11AA850; 1 GunBoat 2 Schooner 3 Brig 4 Frigate 6 ManOfWar 7 Jackdaw
//    8-11 SuperShip 12 Qar 13 Revenge 14 Begin 15 NossoSenhor 16 Eldorado);
//  - the hull drive: Entity::SetGlobalMatrixInternal (0x00528200) with physics, while the hull's ShipPhysicComponent
//    (vtable 0x0272D378, in the entity's component array e+0x60 / u16 count e+0x66) has m_DriveEntity off: else the
//    hull's own buoyancy and AI pull the warp back every frame (v1 9870-9895, run 2026-11-28: 0.7-0.9 m per frame).
// Game tick only (the local player's update thread).
#include "HookMath.h"

#include <cstdint>

namespace v2::engine::ship {

constexpr uint8_t kJackdaw = 7;

struct Hull {
    void*    ent;
    uint8_t  cls;        // 0 = the class gate failed
    float    pos[3];
    float    quat[4];
};

int   List(Hull* out, int cap);                      // every valid ship on the naval list (pure reads + one getter)
void* PlayerShip();                                  // the local player's Jackdaw (Human m_IsOnShipEntity, else m_Data.m_Vehicle)
uint8_t ClassOf(void* ent);
bool  IsShip(void* ent);                             // vtable 0x01E4A128 and readable
bool  Pose(void* ent, float pos[3], float quat[4]);
// m_DriveEntity off on the hull's ShipPhysicComponent; *comp / *saved for the restore. False: no such component.
bool  DriveOff(void* ent, void** comp, bool* saved);
void  DriveRestore(void* ent, void* comp, bool saved);   // only if ent is still that ship and comp still its component
void  Drive(void* ent, HookMath::Transform& m, bool physics);
// The engine's own ship removal (0x01062A80 in sub_17E7970: if (ent+0x5C) [ent+0x5C]->RemoveEntity(ent); World::RemoveEntity
// 0x0070E880 queues it). Only for ships the engine itself built and added (AddEntity set +0x5C and +0xC4); never for a
// clone (docs/v2/evidence/ghost-lifecycle-2026-11-30.md section A).
void  Remove(void* ent);
// The component pointers of a hull (pure reads of e+0x60 / u16 e+0x66, up to cap).
int   ComponentPtrs(void* ent, uint32_t* out, int cap);   // the component pointers themselves (pure reads)
// The GuidanceSystem component's (vt 0x01E4B160) +0x30 object, the one a clone shares with its source through the
// refcounted registry *(0x02AC08A8) (docs/v2/evidence/ghost-lifecycle-2026-11-30.md section C). 0: no such component.
uint32_t GuidanceObject(void* ent);
// DevTools probe (crash 0x0134E162: the puppet entity is built at the address of a replay ship built 0.3-0.9 s before,
// 5 of 5 records): the ship vtable 0x01E4A128 slot 0 (scalar deleting dtor sub_503480, thiscall, retn 4) is swapped at
// init; a watched ship's dtor leaves a CrashCtx crumb with its caller frames. Release builds: no-ops.
bool  InstallDtorProbe();
void  WatchShip(void* ent);
bool  Watched(void* ent);      // any thread; DevTools only (false otherwise)
// DevTools probe: who removes the partner's ghost far away (S-sea-aboard run 3: lost beyond ~1.25 km, the remover unknown;
// it is not the CrowdHerder's crowd cull, which never adopts it). Pass-through detour on the world-remove funnel
// 0x005A8AC0; ProbeRemoveOf(ent) arms it for one entity; TakeRemoveProbe gives its call's return addresses once.
// [Coop] PeerShipKeepFar: S-sea-far run 1 named the remover: the spawning client's unspawn pass (0x5B2000 -> sub_5BF290:
// req+0x2C == 4 -> client vt[4] -> sub_423010 -> 0x5A8AC0). The request reaches that list through sub_5BCBE0 (run 2:
// not sub_79B920); a detour there refuses the naval callers sub_1982900 / sub_1982940 (owner vt[0x4C] says unspawn)
// when the request's entity (its handle at req+0x34, as sub_5BF290 reads it) is a registered ghost; the other three
// callers pass. Any thread: atomics only. Register a ghost on build, unregister it before removing it.
bool  InstallKeepFar();
void  KeepFarSet(int slot, void* ent);         // slot 0..3; null clears
bool  KeepFarTake(uint32_t* caller, uint32_t* refused);
bool  InstallRemoveProbe();
void  ProbeRemoveOf(void* ent);
bool  TakeRemoveProbe(uint32_t frames[10]);
bool  TakeDtorProbe(uint32_t frames[10]);      // the same ghost's destructor callers (needs the dtor probe, sync/ships)
void  RemoveProbeHit(void* ent);               // (the shared detour's DevTools half)
// [Coop] RemoveOnce: the world-removal watch on the same funnel 0x005A8AC0 (release builds too). sub_5A8080 decrements
// ent+0xD0 and queues the removal (0x005A8097); AddEntity's sub_5A7F20 increments it (0x005A7F39). A fast travel's World
// sweep sub_562110 queues one for every entity with +0x50 bit 4 (0x0056217D), ships we built included, while the World
// (and so WorldGen) stays. Track an entity we built; RemoveRequested: a removal of it was queued since (by anyone, us
// too); the owner then forgets it and never removes it again (Remove skips it). Any thread.
bool  InstallRemoveHook();
bool  EnableRemoveWatch();                     // installs the detour and turns the watch on
bool  RemoveWatchOn();
void  Track(void* ent);
void  Untrack(void* ent);
bool  RemoveRequested(void* ent);
uint32_t RemoveWatchHits();
uint32_t RemoveWatchFull();
// [Coop] PeerShipHold: one strong ref of our own on an entity's handle record (0 = not taken); ReleaseRef gives it back
// (the last one queues the engine's destroy, as the engine's own release does). HeldStrong: the record's strong count.
uintptr_t HoldRef(void* ent);
// ent+0xD0: World::AddEntity's count (sub_5A7F20 +1, 0x005A7F39; sub_5A8080 -1, 0x005A8097). Live s7 2026-12-12: a held
// ghost read 0 (not drawn), the partner's ghost on the other copy 1.
int       WorldAdds(void* ent);
bool      ReAdd(void* ent);   // World::AddEntity on the current world (deferred by the engine to the next frame)
void      ReleaseRef(uintptr_t rec);
uint32_t  HeldStrong(uintptr_t rec);

// ---- phase 4b-2: the partner aboard (sync/peership; docs/v2/design/phase4-sea.md) ----------------------------------
// The ship the local player stands on: Human m_IsOnShipEntity only (PlayerShip() also takes m_Data.m_Vehicle).
void* AboardShip();
// GcLShip (vtable 0x026A34E8, classinfo 0x028F0C38, size 0xB70) of a ship entity: sub_1038330(ent, 0) (cdecl; walks the
// entity's logic list, builds and frees a temp array, so game tick only), accepted only with that vtable and +0xA4 ==
// ent (the setter's this+41, read by sub_1220960 at 0x1220A52). Cached per entity by the caller.
void* Logic(void* ent);
void* LogicRaw(void* ent, uint32_t* vt, uint32_t* ownerEnt);   // diagnostics: sub_1038330's answer, unchecked
// The ship's requested sailing state: ShipPhysicComponent RequestedState (WatercraftState, reflected at +0x300,
// ops/tools/cidump.py): SailState enum +0x314, SteeringRatio +0x318 (the rudder input sub_1C80A80 reads: Desired =
// -(+0x318) x params+0xAC), SpeedRatio +0x320. SailManager+0xBC (the sails' mode) copies +0x314 on every update
// (sub_FEDC50, ops/evidence/sail-state.md). GcLShip+0xCC is NOT it for a player ship: S-sea-aboard run 1 read 0 on both
// sailing players' ships for 10 min.
struct Requested { uint32_t sail; float steer, speed; };
bool  GetRequested(void* ent, Requested* r);
// [Coop] ShipSails: detour on the navigation apply step 0x01A64880 (ship.cpp). SetSail(ent, s): every apply on this
// ship's navigation uses sail state s (0..3) instead of its own AI's, for both writers (GcLShip and SetRequestedState).
bool  InstallSailHook();
uint32_t SetSail(void* ent, uint32_t sail);   // returns the ShipPhysicComponent registered (0: not)
void  ClearSail(uint32_t comp);   // by component: the entity may be gone; ClearAllSails on a world reload
void  ClearAllSails();
uint32_t SailApplied();
bool  RequestedRaw(void* ent, Requested* r);       // the same three fields, no range check (diagnostics)
// The ship's wheel entity: the handle GcLShip+0x8E4 that sub_1211A10 (GcLShip vtable slot +0xA0, 0x026A3588) caches
// (the element whose WatercraftControlPoint +0x34 ControlPointType is 1, Wheel). A pure read: null until the engine
// filled the cache.
void* WheelOf(void* gcl);
// CaptainAtWheel, GcLShip+0x39A (the byte sub_11FE840 sets), -1 unread. Read only in this slice.
int   CaptainAtWheel(void* gcl);
// The local water height at (x, y) under a ship: sub_1C4FDB0 (thiscall on its ShipPhysicComponent, one arg = &pos4,
// retn 4, st0) = max(comp+0x28C WaterPlaneHeight, sub_9556B0(ocean comp+0x360, pos)); 0 when comp+0x360 is null (then
// false here). The buoyancy reaches it from sub_1C75950 / sub_1C9EC70.
bool  WaterAt(void* ent, float x, float y, float* h);
// HalfExtent (ShipPhysicComponent reflected Vec4 at +0x170, ops/tools/cidump.py), x and y; false when not sane.
bool  HalfExtent(void* ent, float* hx, float* hy);
// Any entity's m_GlobalMatrix (a pure read; the partner's body too).
bool  EntityMatrix(void* ent, HookMath::Transform* m);

// ---- [Coop] WalkPartnerShip: standing on the partner's ghost (sync/walkship; docs/v2/design/walk-partner-ship.md) ----
// The partner ghosts, registered by sync/peership (slot = peer 0..7, null clears). Any thread: atomics.
void  GhostSet(int slot, void* ent);
bool  IsGhost(void* ent);
// On: PlayerShip() and AboardShip() never answer a registered ghost. A player standing on a ghost gets its Human
// m_IsOnShipEntity set to it by the engine (HumanGround sub_1D45570 -> Human::SetOnShip sub_16B04F0, kind 29 support);
// then PlayerShip() takes m_Data.m_Vehicle, else the last own Jackdaw it answered (still a ship, not a ghost).
void  ExcludeGhosts(bool on);
uint32_t GhostExclusions();   // answers that skipped a ghost (diagnostics)
void* OnShipRaw();            // Human m_IsOnShipEntity as the engine left it (a ghost too; diagnostics)
// The local player's physics support (pure reads, game tick). cc = Human::GetCharacterComponent (0x005FC130), accepted
// only with the CharacterController vtable 0x01E6EE10; father = the object of the handle at cc+0x2C (PhysicComponent
// m_HierarchyFatherHandle: sub_73EDB0 reads it, sub_7437A0 writes it), valid while *(container+8) < 0; owner = *(father+8)
// (sub_73EDC0); chain = owner and its parents along entity+0x58 (sub_51D580's walk), at most 5; hier = *(father+0x24)
// (the PhysicHierarchy AddChild 0x74DAA0 makes).
struct Support { void* cc; void* father; uint32_t fatherVt; void* owner; void* chain[5]; int n; void* hier; };
bool  LocalSupport(Support* s);
// How far the father's PhysicHierarchy snapshot (hier+0x60, the translation row sub_74F750 copies) lags its owner's
// m_GlobalMatrix translation, in metres. False when unreadable or when the owner has an entity father (*(owner+8) != 0:
// then sub_74F750 reads sub_6BC3A0, not owner+0x10).
bool  HierarchyLag(void* father, float* lag);
// sub_74F750 (thiscall, no stack args, retn; 0x48 B): the engine's hierarchy update for one father. It moves every child
// by the father's motion since its snapshot (sub_74EF20 -> child vt[+0x134], CharacterController 0x7B34C0 adds it to
// m_ExtraDisplacement) and takes a new snapshot, so a second call in a row moves nothing. Needs father+0x24. Game tick.
bool  HierarchyUpdate(void* father);

}  // namespace v2::engine::ship

#pragma once
// Engine layer: chests and collectibles ([Coop] SharedCollect, [Log] CollectProbe; docs/v2/design/shared-collect.md).
// IDA 9.3 on AC4BFSP.exe (image base 0x400000), 2026-12-07:
//  - A collectible is a GcLCollectable (vt 0x02716B00, 0x7C; ConcreteLogic at +0x70) whose logic is a concrete statechart
//    (base GcLConcreteCollectable vt 0x02687960): Chest 0x0272BF68 (0x370; ChestEntity handle +0xC0), Spawned 0x026F7290
//    (0x140; CollectableEntity +0xE8), Page 0x026FA2B8, Domino 0x026F0AF0, NavalSupplyDrop 0x026F76E0,
//    SpawnedInteractable 0x027135E8 (class map ops/tools/known.py).
//  - Every trigger and typed event a statechart owner receives goes through sub_A00FD0 (thiscall runtime = owner+0x20,
//    Ev* ev, owner, arg; retn 0Ch; its 4 callers: sub_A014A0 plain trigger, sub_A01440 / sub_A014F0 / sub_A01580 typed
//    events). Ev (16 B): +0 event object or 0, +4 / +8 -1, +0xC u16 trigger or event-type index, +0xE u16 flags (bit 0 =
//    typed event). It queues the event in a ring when the runtime is busy (0x00A00FDC), else runs it.
//  - The chest's statechart is built by sub_1C584F0 (18 chest triggers 0x04E3D46C..0x04E3D4B0, transitions by
//    sub_9F1610, typed reactions by sub_9F1540). GcLCollectableChestEvent (class 0x0289A5E8, vt 0x02687938) is the open
//    request: in three closed states its reactions (sub_1C59230 / sub_1C592A0 / sub_1C8A390) fire chest trigger
//    *0x04E3D478, which leads to the opened state. The opened state's enter sub_1C64790 (via thunk sub_1C709E0, state
//    vtable slot 0x0272B1EC) opens the lid (sub_6D25E0), gives the chest's reward through sub_FF1800(chest, entity)
//    (money and items -> the inventory adder sub_19DB360) to the entity *(*(*(chest+0x20)+0x70)+0x1E8)->vt[1](), and
//    fires IGcLCollectable ItemCollected (*0x04E27264) on the chest. Collected is *0x04E2725C, Lost *0x04E27260
//    (registration order sub_19CD3A0 matches the PS3 names; ops/evidence/need-re-closure-naval-world-2026-11-27.md Q3).
//  - The inventory adder sub_19DB360: thiscall(&h, count, type, a, b, c), retn 14h, aligned frame 53 8B DC 83 EC 08;
//    h = *(*(ent+0xE8)+0x1C) (sub_6F5F70). Every grant found statically uses it (shared-rewards.md 1a).
// The probe (InstallProbe) observes both, filtered to collectible owners / the three IGcLCollectable triggers / the chest
// event, and the census finds the live collectibles by a heap scan for their vtables (worker thread, pure reads).
#include <cstdint>

namespace v2::engine::collect {

enum Kind : uint8_t { kNone = 0, kChest, kSpawned, kPage, kDomino, kSupply, kSpawnedInteract, kConcrete, kCollectable, kOther };
Kind        KindOf(uint32_t vt);
const char* KindName(Kind k);

// ---- the probe (observe-only; detours: pure reads and atomics) ------------------------------------------------------
struct Fire {
    void*    owner; uint32_t ownerVt;
    uint16_t idx, flags;          // Ev+0xC, Ev+0xE
    uint32_t evObj, evVt;         // the typed event object and its vtable (0 for a plain trigger)
    uint8_t  evBytes[16];         // the event object's first 16 bytes (typed events only)
    int32_t  arg;
    uint32_t ret, ret2;           // our caller (one of the 4) and its caller
    uint32_t tid; uint64_t us;
};
struct Add {
    uint32_t h;                   // the inventory handle value (*ecx)
    int32_t  count, type, a, b, c, result;
    uint32_t ret, tid; uint64_t us;
};
bool InstallProbe();              // init thread
int  DrainFires(Fire* out, int cap);   // game tick
int  DrainAdds(Add* out, int cap);     // game tick
uint32_t ProbeDropped();          // ring overruns
// The runtime trigger indices (0 until the engine registered them): Collected, Lost, ItemCollected, chest open (*0x04E3D478)
uint16_t TrigCollected(); uint16_t TrigLost(); uint16_t TrigItemCollected(); uint16_t TrigChestOpen();

// ---- the census (heap scan for collectible vtables; worker thread) ---------------------------------------------------
constexpr int kMaxObjs = 512;
struct Obj { uint32_t ptr, vt; uint32_t concrete; };   // concrete: GcLCollectable+0x70 (0 for a concrete itself)
void StartCensus();               // no-op while one runs
bool CensusDone(int* n);          // true once a scan finished since the last Start; *n objects
const Obj* CensusObjs();          // valid after CensusDone until the next Start

// ---- game tick helpers ------------------------------------------------------------------------------------------------
// Identity across copies is the logic object's entity position, not GetObjectID: S-collect arm 0 run 2 (2026-12-07, ASI
// 4666fbba) read the same chest at (77.93, -19.81, 0.44) as 510101F445C766EC on the host, 014000000F240000 on the guest and 0
// on the host after its open (these objects are not registered; the call read garbage, and faulted in try 1).
bool     OwnerPos(void* concrete, uint32_t vt, float out[3]);   // spawned: SpecPos (frame 1 or 3); else EntPos(EntityOf(concrete, vt))
// A Spawned collectible's authored spawn point (IDA 9.3 AC4BFSP.exe, 2026-12-07): its ctor (0x017EA880) builds
// CollectableSpecification at +0x88 with sub_501D70 = SpawningSpecification (vt 0x01E4A278), whose +0x28 is the position
// params (zeroed at 0x00501DDC). For SpawnPositionStaticParams (vt 0x01E5F428) sub_69D090 computes the world point: local
// xyz at params+0x10, anchor handle at params+0x30; when the anchor's +8 is 0 the frame is the anchor's matrix at +0x10
// (rows +0x10/+0x20/+0x30, translation +0x40), else sub_6BC3A0(parent) (not called here). No anchor: local is world.
// Returns the frame: 0 no static position params (or not a Spawned), 1 anchored world point, 2 parent frame (not read),
// 3 no anchor. *anchorVt = the anchor's vtable (0 when none). The point exists before the entity spawns near a player.
int      SpecPos(void* concrete, uint32_t vt, float out[3], uint32_t* anchorVt);
uint64_t PosKey(const float p[3]);                // 0.25 m grid (int16 x, y, z) for log keys only; match by distance
// [Coop] CollectCoordEntity: supply drop / domino entity through the coordinator chain (see collect.cpp EntityViaCoord).
void     SetCoordEntity(bool on);
uint32_t EntityOf(void* concrete, uint32_t vt);   // chest +0xC0 / spawned +0xE8 handle -> entity (0 when none)
// Probe aid: the dwords of obj[0, len) that are an Entity (vtable 0x01E4CE90) directly or through an engine handle;
// out[i] = { offset | 0x80000000 when through a handle, entity }. For the kinds with no known entity field (page, domino,
// supply drop) and an un-spawned Spawned (CollectableEntity 0).
int      EntityScan(const void* obj, uint32_t len, uint32_t out[][2], int cap);
uint32_t SizeOf(uint32_t vt);                     // class size from the class map (0 when not a collectible class)
bool     EntPos(uint32_t ent, float out[3]);
uint32_t PlayerEntity();          // World::GetPlayer
uint32_t InventoryHandle(uint32_t ent);   // *(*(ent+0xE8)+0x1C) (sub_6F5F70), 0 when unreadable
// The engine's plain trigger post sub_A014A0(owner, idx, 0) (thiscall, retn 8; mov ecx,[ecx+20h] -> sub_A00FD0) on a
// collectible owner that still has vtable vt and a statechart runtime at +0x20. Game tick only.
bool     FireTrigger(void* owner, uint32_t vt, uint16_t idx);
// The builders' trigger tables used for roles: the chest's 18 (sub_1C584F0 stores sub_9F17B0 results at 0x04E3D46C ..
// 0x04E3D4B0) and IGcLCollectable's 3 (sub_19CD3A0: 0x04E2725C Collected, 0x04E27260 Lost, 0x04E27264 ItemCollected).
constexpr uint32_t kChestTrigFirst = 0x04E3D46Cu, kChestTrigLast = 0x04E3D4B0u;

}  // namespace v2::engine::collect

#pragma once
// Object SDK: spawn, place and remove any world object the way the engine does (docs/v2/re/object-spawning.md). The engine
// makes every runtime object except AI bodies (spawner-system.md) the same way: Instantiate a template entity (a loaded
// Entity used as a prototype), SetPosition, World::AddEntity. Removal is World::RemoveEntity; the queued command holds a
// strong reference until it runs, and an instantiated entity carries the runtime flag (+0x50 bit 2), so a world unload
// sweeps it (entity-lifecycle.md F4).
//
// Gate: Gate() runs once on the init thread; every entry's signature must match at its VA (objsdk_sigs.h, offline twin
// tools/objsdk_sigs_check.py). Any mismatch leaves the SDK off and every call returns kNotReady.
// Threads: Spawn/Place/Remove on the game tick only (the engine's own callers run on their owner's update). Reads go
// through mem::Read. Binary: AC4BFSP.exe 1.08 only; AC4BFMP.exe is not covered (§8 of the doc).
//
// Probe ([Dev] ObjectProbe=1): observe-only hooks on Instantiate and the queued world add record every runtime object the
// engine makes (caller, template, the new entity's component classes); the tick logs each new (caller, classes) key once
// and a summary every 30 s. Test ([Dev] ObjectSpawnTest=N): N s after the first in-world tick, clone the nearest placed
// entity of each wanted class in front of the player and check it (§9 of the doc).
#include <cstddef>
#include <cstdint>

namespace v2::engine::objsdk {

enum Result : int { kNotReady = -2, kFailed = -1, kDone = 1 };

bool Gate();
bool Ready();

// Instantiate `templ` (any loaded entity: a placed object, a settings template, a worn weapon). Returns the new entity
// (not in any world yet), or null.
void* Instantiate(void* templ);
// Writes the entity's translation (x, y, z); rotation kept. Before or after AddEntity.
int SetPosition(void* ent, float x, float y, float z);
// Queue the entity into `world` (processed by the engine's command drain, usually the same frame).
int AddToWorld(void* world, void* ent);
int RemoveFromWorld(void* ent);          // its own world (+0x5C); kFailed when it is in none
// Convenience: Instantiate + SetPosition + AddToWorld. Null on any failure.
void* Spawn(void* templ, void* world, float x, float y, float z);

// Reads (any thread, pure): the entity's world (+0x5C), world-membership count (+0xD0), translation (+0x40).
void* WorldOf(void* ent);
int   MemberCount(void* ent);
bool  Position(void* ent, float out[3]);
// Class name of any reflected object (vtable slot 5 getter `A1 imm32 C3` / `B8 imm32 C3` -> class record, name at +0xC),
// or nullptr. The entity's components: +0x60 array, u16 count +0x66.
const char* ClassName(const void* obj);
int Components(void* ent, void** out, int cap);
bool HasComponent(void* ent, const char* className);
// Game tick, pure reads: every entity of world (its list +0x80 / count +0x84 of handle records; sub_562110 reads it the
// same way), at most cap; -1 unreadable. DescribeEntity: "Class:Component,Component,..." (24 components at most).
int  WorldEntityList(void* world, uint32_t* out, int cap);
void DescribeEntity(void* ent, char* out, size_t cap);

// Init thread: [Dev] ObjectProbe / ObjectSpawnTest (both default 0).
void InitDev();

}  // namespace v2::engine::objsdk

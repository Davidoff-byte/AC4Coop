#pragma once
// Engine layer: gameplay coordinators (read-only). The chain, from reflection (ops/evidence/coordinator-structure-2026-11-21.md,
// v1 src/coord_enum.cpp, measured live there: 83 coordinators over 4096 entities):
//   entity +0x60[] (u16 count +0x66)  GameplayCoordinatorComponent (vtable 0x01E6D9B0, classinfo 0x027AFEF0)
//     +0x60 Coordinator (AbstractGameplayCoordinator)  +0x64 GameplayLogic (a GcL*, named by its vtable)
// Pure reads (mem::Read), game tick. No engine calls.
#include <cstdint>

namespace v2::engine::coord {

constexpr uint32_t kVtGroupManipulation = 0x02725CF0;   // GcLGroupManipulation (size 0x1E0, ctor-side dtor sub_1BE2630)

struct Logic { void* ent; void* logic; uint32_t vt; float pos[3]; };

// Every coordinated logic object on World::m_EntityManager's entities (onlyVt 0 = any). Returns the count written.
int Collect(Logic* out, int cap, uint32_t onlyVt);

// The members of every hireable group's spot (play59, [Log] Hire): GcLGroupManipulation +0x198 array of 8-byte entries
// {handle, 0}, u16 count +0x19E (its destructor sub_1BE2630 -> sub_128E040); *handle = the member entity. A courtesan or
// mercenary leaves the list when it leaves the spot (hired, or joining a fight: 4 -> 0 in 7 s on the guest, play59) and its
// BhvGenericNPC +0x14 tag goes 318C -> 0000. spot = the coordinator entity's position (equal on both copies, play59).
struct Member { void* ent; float spot[3]; };
int Members(Member* out, int cap);

}  // namespace v2::engine::coord

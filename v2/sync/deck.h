#pragma once
// sync/deck ([Coop] CrewDeck): a body's pose in the frame of the ship it stands on, so a replica crew member is placed on
// this copy's own hull of that ship wherever that hull is drawn (docs/v2/re/ship-crew.md F-2).
// Why: a replica guard is placed in world space at host now - GuardDelayMs (150 ms, owned.cpp PublishPlans), while the
// hull under it is drawn at host now - AiShipDelayMs (400 ms, ships.cpp Drive) or PeerShipDelayMs (250 ms, the ghost):
// a crew member sat speed x 0.25 s (x 0.10 s on the ghost) off its deck spot, 2.5 m at 10 m/s.
// A ship is named the same on every copy: kind 1 = a host AI ship by its host NetId (sync/ships), kind 2 = the Jackdaw
// of peer id (the player's own ship on that peer's copy, its ghost elsewhere, sync/peership).
// Frames are row-vector (world = local x R + t), the ship entity's m_GlobalMatrix (entity +0x10), as walkship uses.
#include <cstdint>
#include "../engine/HookMath.h"

namespace v2::deck {

struct Ref { uint8_t kind = 0; uint32_t id = 0; };
constexpr uint8_t kAiShip = 1, kJackdaw = 2;

// The ship this world pose stands on in this copy (inside its hull box: half extents from its physic +0x170, +1 m, from
// 3 m below to 40 m above its origin) and the pose in that ship's frame. False: on no ship we can name. Tick thread.
bool Find(const float pos[3], const float quat[4], Ref& ref, float lpos[3], float lquat[4]);
// This copy's entity for ref (null: none here). Tick thread.
void* Resolve(const Ref& ref);
// The world matrix of a ship-local pose on hull, read now (any thread: guarded reads). False: hull unreadable.
bool ToWorld(void* hull, const float lpos[3], const float lquat[4], HookMath::Transform& out);

}  // namespace v2::deck

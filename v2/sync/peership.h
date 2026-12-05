#pragma once
// sync/peership: phase 4b, the partner's Jackdaw ([Coop] PeerShip, default 0; docs/v2/design/phase4-sea.md).
// - Each copy streams its own Jackdaw (wire::kPeerShip, 20 Hz, host-timeline stamps) while engine::ship::PlayerShip() has
//   one.
// - The other copy keeps an engine-built Jackdaw for that stream (engine/spawnlib WantJackdaw: the player template on a
//   cloned AI ship spec; S-ghost-build PASS run 2).
// - It drives that Jackdaw from the shared interp buffer at PeerShipDelayMs with the 4a writer (m_DriveEntity off, then
//   Entity::SetGlobalMatrixInternal with physics), and removes it (World::RemoveEntity) 5 s after the stream stops.
// - Phase 4b-2 (each behind its own flag, default 0): the record also carries the sender's deck pose (its player matrix in
//   its ship's frame, same tick, same stamp), its requested sail / steering / speed and CaptainAtWheel.
//   PeerShipDeck: the partner's body is drawn at that deck pose times the ghost pose, and the body's own update writes the
//   ghost and then the body from one plan (sync/avatar asks DeckPlan); this tick writes the ghost when that update did not
//   apply the last plan. PeerShipWater: the ghost's height is the local water plane under it plus our own Jackdaw's
//   measured draft, its tilt the plane normal. PeerShipSails: the partner's ShipPhysicComponent RequestedState (sail,
//   steering, speed) is written into the ghost's every frame. Measured always: deck slip, keel vs our own Jackdaw, sails.
// Game tick only.
#include "../engine/HookMath.h"

namespace v2::peership {
void Init();
// Game tick, after this module's tick (sync/avatar, order 300): the partner's body pose on its ghost's deck this tick, and
// the ghost pose its own update must write first (*ghost null: this tick wrote the ghost itself), with the plan's time.
bool DeckPlan(unsigned char peer, HookMath::Transform* puppet, void** ghost, HookMath::Transform* ghostM, unsigned long long* planUs);
// [Coop] Naval (sync/ships): our ghost of a partner's Jackdaw (null: none in this world), and the hull its owner streams.
void* GhostEntity(unsigned char peer);
bool  GhostHull(unsigned char peer, float* hull, float* maxHull);
// [Coop] PeerShipLook (sync/shiplook): remove our ghost of this partner's Jackdaw at this module's next tick; the usual
// ask builds it again (5 s after the last ask, in range). False: no ghost now.
bool  RebuildGhost(unsigned char peer, const char* why);
}

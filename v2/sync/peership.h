#pragma once
// sync/peership: phase 4b, the partner's Jackdaw ([Coop] PeerShip, default 0; docs/v2/design/phase4-sea.md).
// - Each copy streams its own Jackdaw (wire::kPeerShip, 20 Hz, host-timeline stamps) while engine::ship::PlayerShip() has
//   one.
// - The other copy keeps an engine-built Jackdaw for that stream (engine/spawnlib WantJackdaw: the player template on a
//   cloned AI ship spec; S-ghost-build PASS run 2).
// - It drives that Jackdaw from the shared interp buffer at PeerShipDelayMs with the 4a writer (m_DriveEntity off, then
//   Entity::SetGlobalMatrixInternal with physics), and removes it (World::RemoveEntity) 5 s after the stream stops.
// - Phase 4b-2 (each behind its own flag, default 0): the record also carries the sender's deck pose (its player matrix in
//   its ship's frame, same tick, same stamp), its SailState and CaptainAtWheel. PeerShipDeck: the partner's body is drawn
//   at that deck pose times the ghost pose just written (sync/avatar asks DeckMatrix). PeerShipWater: the ghost's height
//   and tilt come from this machine's water under it plus an EMA draft (v1 ShipLocalWater). PeerShipSails: the partner's
//   SailState goes to the ghost through the engine setter. Measured always: deck slip, keel vs our own Jackdaw, sails.
// Game tick only.
#include "../engine/HookMath.h"

namespace v2::peership {
void Init();
// Game tick, after this module's tick (sync/avatar, order 300): the partner's body pose on its ghost's deck this tick.
bool DeckMatrix(unsigned char peer, HookMath::Transform* out);
}

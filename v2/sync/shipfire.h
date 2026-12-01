#pragma once
// sync/shipfire ([Coop] PeerShipFire, default 0; needs PeerShip): the partner's broadsides are fired by its ghost here.
// - Each copy watches its own Jackdaw's fire signal (engine/shipfire) and sends each broadside's side to every peer
//   (wire::kShipFire, reliable).
// - The other copy orders the sender's ghost to fire that side (the engine's scripted fire order), and counts the fire
//   signal the ghost then raises (the oracle's proof that the ghost fired).
// - The ghost's own hits apply nothing (engine/pvp SetGhostShotDrop): the partner's copy decides its real hits.
// - [Dev] ShipFireTestSec (DevTools): each copy orders its own Jackdaw's broadside every N s, sides 0-3 in turn.
// Game tick only.
namespace v2::shipfire {
void Init();
}

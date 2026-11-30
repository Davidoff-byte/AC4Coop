#pragma once
// sync/peership: phase 4b, the partner's Jackdaw ([Coop] PeerShip, default 0; docs/v2/design/phase4-sea.md).
// - Each copy streams its own Jackdaw (wire::kPeerShip, 20 Hz, host-timeline stamps) while engine::ship::PlayerShip() has
//   one.
// - The other copy keeps an engine-built Jackdaw for that stream (engine/spawnlib WantJackdaw: the player template on a
//   cloned AI ship spec; S-ghost-build PASS run 2).
// - It drives that Jackdaw from the shared interp buffer at PeerShipDelayMs with the 4a writer (m_DriveEntity off, then
//   Entity::SetGlobalMatrixInternal with physics), and removes it (World::RemoveEntity) 5 s after the stream stops.
// Game tick only.
namespace v2::peership {
void Init();
}

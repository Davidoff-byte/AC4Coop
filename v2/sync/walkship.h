#pragma once
// sync/walkship ([Coop] WalkPartnerShip, default 0; docs/v2/design/walk-partner-ship.md): standing on the partner's
// ghost Jackdaw while it sails, and leaving it again.
// - The engine carries a player on a ship through the physics hierarchy: HumanGround makes the CharacterController a
//   child of the ship component it stands on (sub_16DE6A0 -> sub_7437A0), and every Entity::SetGlobalMatrixInternal with
//   physics on the ship runs ShipPhysicComponent slot 47 (sub_1C80420) -> sub_74F750, which pushes the ship's motion into
//   the child (CharacterController vt[+0x134] 0x7B34C0, m_ExtraDisplacement). The ghost is written that way already.
// - Riding = our CharacterController's hierarchy father belongs to a partner ghost (its owner entity or a parent of it).
// - With the key: our own Jackdaw stays ours (engine/ship ExcludeGhosts: PlayerShip / AboardShip skip ghosts); a ghost we
//   ride is written only by this tick (peership asks Riding); after that write the father's hierarchy update runs once more
//   (engine/ship HierarchyUpdate, idempotent) and the probe counts whether it still had motion to deliver.
// - "[WalkShip] pos" every 0.5 s within 60 m of a ghost, "[Stats] walkship" every 5 s. Game tick only.
namespace v2::walkship {
void Init();
// Game tick (sync/peership, before its deck path picks the writer): we rode this peer's ghost on the last tick.
bool Riding(unsigned char peer);
// Game tick (sync/peership): right after this tick wrote that peer's ghost with Entity::SetGlobalMatrixInternal.
void AfterGhostWrite(unsigned char peer, void* ghost);
// DevTools pilot (game tick, the player frame): put our player on the first partner ghost here.
// mode 2: our position in our own ship's frame + (x, y, z), on the ghost (the same Jackdaw model); mode 3: the point
// (x, y, z) in the ghost's frame. Our rotation is kept relative to the ship we stand on (mode 2) or to the ghost (mode 3).
// 0 done, -1 no ghost / no player / no own ship (mode 2), -2 the write failed.
int  TestBoard(int mode, float x, float y, float z);
}

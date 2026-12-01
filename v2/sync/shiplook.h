#pragma once
// sync/shiplook: the partner's ghost Jackdaw wears the partner's ship customization ([Coop] PeerShipLook, default 0; needs
// PeerShip; docs/v2/design/ghost-appearance.md).
// - Each copy reads its own Jackdaw's selection (engine/shiplook OwnSelection: the group-tag keys of PlayerShipManager
//   +0x438's RowSelector, base tags + the tags of every owned ship upgrade) once a second and sends it (wire::kPeerShipLook,
//   1 Hz and on change) when every key maps back to its own entry.
// - The other copy hands engine/spawnlib a provider: a Jackdaw build for that partner gets a RowSelector with the partner's
//   keys at params+0x14, the engine's own player step. A ghost built with another selection than the partner's latest
//   record is rebuilt (peership::RebuildGhost, at most once per 20 s).
// - Every Jackdaw build's read-back (the keys the engine copied into params+0x3C) is logged "[Look] ghost readback".
// Game tick only.
namespace v2::shiplook {
void Init();
}

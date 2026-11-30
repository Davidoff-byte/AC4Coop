#pragma once
// sync/forts ([Coop] Forts, default 0; phase 5c, docs/v2/design/phase5-naval.md): each player's cannon hits on a naval
// fort's towers are replayed on the other copy (engine/fort), with that copy's ghost of the shooter's Jackdaw as the
// attacker, so both copies run the engine's own tower -> fort cascade from the same hits. Symmetric (no owner): every
// copy sends its own hits and replays the others'. Needs PeerShip (the ghost is the attacker). Game tick only.
namespace v2::forts {
void Init();
}

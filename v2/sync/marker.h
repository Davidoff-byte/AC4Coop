#pragma once
// sync/marker ([Coop] PartnerMarker, default 0): the partner on our minimap and world map: the engine's own follow
// icon (engine/mapicon, type 0x29, the escort / follow NPC marker) on the partner's body here (avatar puppet), else on
// our ghost of its Jackdaw. Re-keyed when that entity changes (a rebuild, a world reload). Game tick only.
namespace v2::marker {
void Init();
}

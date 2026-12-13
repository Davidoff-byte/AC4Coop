#pragma once
// sync/puppetlook ([Coop] PuppetLook, default 0): the partner's body wears the partner's outfit choice.
// The puppet is built from OUR cached EntityBuilder [0x04DEEF94] and RowSelector [0x04DEEF90] (engine/puppet Build), so
// it wore our own outfit. The player's spawn (sub_195E320 -> sub_130B700 / sub_12F9C90, IDA 2026-12-13) picks the
// builder from the worn outfit item (sub_12E7BC0 on the item's handle) and fills the selector; both are cached there.
// - Each copy reads its own (engine/puppet OwnLook: the selector's group-tag keys and the builder's object id) once a
//   second and sends them (wire::kPuppetLook, 1 Hz and on change).
// - The other copy builds the partner's body with them: mode 1 the keys (our selector bytes, their tags: the
//   engine/shiplook MakeSelectorFrom step), 2 also the partner's builder when it is loaded here, 3 also asks the loading
//   thread for it (sub_A2A6C0, the engine's own player load call; UNVERIFIED live). A body built with another look than
//   the partner's latest is rebuilt (sync/avatar), at most every 15 s.
// [Coop] PuppetWeaponItems (default 0): also a fmt 2 record with the worn weapons' item ids (WeaponComponent+0x38),
// compared against ours and logged ([GearItem]); a measurement, nothing is applied (docs/v2/design/customization-relay.md).
// Game tick only.
#include <cstdint>
#include "../engine/puppet.h"

namespace v2::puppetlook {
void     Init();
bool     Get(uint8_t peer, engine::puppet::Look* out);   // false: no record from that peer (or the module is off)
uint32_t HashOf(uint8_t peer);                           // 0: none
void     NoteBuilt(uint8_t peer, const engine::puppet::LookUsed& u);   // stats and the log line of a build
// [Coop] PuppetWeaponItems: the partner's worn weapons (WeaponType, ItemSettings id), n <= 8; 0 when none received
int      Items(uint8_t peer, uint8_t types[8], uint64_t items[8]);
bool     OwnItemsKnown();                                // our own worn weapons were read (else every compare is unknown)
uint64_t OwnItem(uint8_t type);                          // our worn weapon's item id of that type (0: none)
}

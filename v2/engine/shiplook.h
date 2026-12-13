#pragma once
// engine/shiplook: the player Jackdaw's look as the engine builds it ([Coop] PeerShipLook; docs/v2/design/ghost-appearance.md).
// The Jackdaw's parts (sails, figurehead, wheel, upgrade parts) are rows of its BuildTable picked at build time by a
// RowSelector's group tags: base tags + the GroupTags of every owned ship upgrade (ShipUpgradeSettings +0x10), cached at
// PlayerShipManager [0x04DEEDDC] +0x438 by sub_1307850 and handed to the spawn params at +0x14 (0x01309671).
// A group tag is a registry entry whose u32 key (+0) the registry [0x02AC2704] maps back (sub_717C30): keys cross copies.
#include <cstdint>

namespace v2::engine::shiplook {

constexpr int kMaxKeys = 52;   // the record: 14 B + 4 B a key within kMaxRecordPayload 240

struct Own {
    int      n = -1;           // -1: no PlayerShipManager / selector yet
    int      bad = 0;          // keys the registry does not map back to their own entry (the key layout would be wrong)
    uint64_t tplId = 0;        // the cached template's object id (psm+0x48C handle container +0xC / +0x10), diagnostics
    uint32_t keys[kMaxKeys] = {};
    int      extra[3] = { -1, -1, -1 };   // counts of our selector's +0x8 / +0x14 arrays and whether +0x10 has an object
};

// Game tick: our own Jackdaw's selection (memory reads + one registry lookup a key).
Own OwnSelection();

// Game tick: a fresh engine RowSelector, a duplicate of our own psm+0x438 whose group tags are these keys' entries here.
// 0 when any key is unknown here, or no selector / registry yet (*missed counts the unknown keys). The caller hands it to
// the spawn params (SetSelector), which own and free it.
uintptr_t MakeSelector(const uint32_t* keys, int n, int* missed);
// The same from another RowSelector (src: its bytes, +0x1C pointed at these keys' entries), e.g. the player's cached
// selector [0x04DEEF90] for the partner's body ([Coop] PuppetLook). The caller hands it to a build that consumes it.
uintptr_t MakeSelectorFrom(uintptr_t src, const uint32_t* keys, int n, int* missed);
// [Coop] ShipLook: the same with the copy's builder handle (+0x10) set to `builder` (a handle container; 0 = src's own).
uintptr_t MakeSelectorWith(uintptr_t src, uintptr_t builder, const uint32_t* keys, int n, int* missed);

// Game tick: params+0x14 = rs, the engine's own setter sub_872BF0 (as 0x01309671 after the template).
void SetSelector(uintptr_t params, uintptr_t rs);

// Any thread, memory reads only: the group-tag keys of the RowSelector at rs (-1: unreadable).
int SelectorKeys(uintptr_t rs, uint32_t* keys, int max);

uint32_t Hash(const uint32_t* keys, int n);   // FNV-1a over the key sequence (order counts)

}  // namespace v2::engine::shiplook

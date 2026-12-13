#pragma once
// Engine layer: the game's item -> entity table ([Coop] PuppetWeaponTemplates; docs/v2/design/customization-relay.md).
// IDA on AC4BFSP.exe, 2026-12-13 (every address read there):
//  - EconomicSystemSettings (vt 0x02729190, class info 0x02AAC0D4, id 0xC2F2E93E, size 0x108) EMBEDS its
//    InventoryItemSettingsRepository at +0x3C (the repository's vtable 0x0271CF3C sits at ESS+0x3C: ESS slot 7
//    sub_1C15400 calls (ESS+0x3C)->vt[7] = sub_1B13010; slot 14 sub_1C1CDD0 runs sub_1B099D0(ESS+0x3C)), and the initial
//    repository at +0x60.
//  - Repository (size 0x24): +0x0C InventoryItemSettingsEntities (pointer array, u16 count +0x12), +0x14
//    PlayerWeaponsInventoryItemSettingsEntities (pointer array, u16 count +0x1A). So ESS+0x48 / +0x4E and +0x50 / +0x56.
//  - InventoryItemSettingsEntity (id 0x630FC49A, 0x10 bytes, no vtable): +0 Handle<InventoryItemSettings> (container
//    pointer), +4 Reference<Entity> RefEntity, +8 Handle<Entity> HandleEntity, +0xC bool AlwaysLoaded.
//  - The instance is the global [0x04E3C820] (found 2026-12-13 in sub_12FA080 0x012FA15B: `mov edi, [0x04E3C820]; lea eax,
//    [edi+50h]` as sub_1C1CF70's PlayerWeapons list), vtable and repository vtable checked. Fallback, the earlier way: walking the engine's handle table, read only: HandleManager 0x04DD5FA0 +0x98 page
//    descriptors {entries, count, free head} (12 bytes, u16 count +0x9E), 20-byte entries {object, soft, flags, id u64}
//    (sub_A0BBF0 insert, sub_A08810 page init: free entries carry flag 0x4000000 and object 0); a loaded entry has bit 31
//    of +8 (the engine's handle rule). UNVERIFIED live that ESS is registered there: the walk logs what it finds.
// Game tick only. Pure reads, plus one CreateReference (0xA0BE50, engine/puppet HeldResource) on the found id.
#include <cstdint>

namespace v2::engine::itemtable {

// Tick: advances the walk (a bounded number of entries per call) until the table is found; true once it is.
bool Find();
// The template entity for an item id (an InventoryItemSettings object id, e.g. WeaponComponent+0x38): HandleEntity's
// object when loaded, else RefEntity's; nullptr when the item has no entry or its entity is not loaded here. *inTable:
// whether the item has an entry at all. Never asks for a load.
void* TemplateOf(uint64_t itemId, bool* inTable = nullptr);
// [Dev] FakeWeaponItemAt (the test rig's unattended weapon change): an item of the PlayerWeapons array, other than
// `exclude`, whose entity is loaded here and is a weapon of `type`; 0 when none. Pure reads.
uint64_t OtherLoadedWeapon(int type, uint64_t exclude);
// [Dev] ToolUnlock: one PlayerWeapons entry and its progression state. The progression repository is the manager at
// [0x04DEEDDC] +0x214 (array +0x218, u16 count +0x21E): sub_13B0AA0 (read-only find) / sub_116CB60 (find or create) match
// an InventoryItemData (vt 0x0269B930, 0x14 bytes) by its +4 == the Handle<InventoryItemSettings> container pointer (the
// InventoryItemSettingsEntity's +0). Data +0x10 New (ActionSetInventoryItemSettingsNew sub_19C4960, cleared on buy by
// sub_1B0E010), +0x11 Available (ActionSetInventoryItemSettingsAvailable vt 0x02694BE8 slot 22 sub_10A84C0 writes it;
// sub_19DC9A0 reads it; sub_198E310 hides an entry's entity while it is 0).
// The entity id the game itself loads for an item at a player build (sub_12FA080: ISE via sub_1C1CF70, handle via
// sub_1B04B30 = AlwaysLoaded ? RefEntity : HandleEntity, then sub_A2A6C0 by that id when it is not loaded). 0 = no entry.
// Pure reads; nothing is loaded (docs/v2/design/customization-relay.md "Loading the partner's weapon template").
uint64_t LoadIdOf(uint64_t itemId, bool* alwaysLoaded = nullptr);

// CORRECTION 2026-12-13 (integrator arm 0: no entry found for any of 86 items): the readers use sub_116CC80, which returns
// a static default InventoryItemData with New = 1, Available = 1 (word 257 at +0x10) when an item has no entry. So no entry
// means AVAILABLE; only an item the game explicitly changed has one. IsAvailable sub_1B09E40(settingsHandle) = the
// category entry's +0x18 (list [0x04DEEDDC] +0x208: array +0x20C, u16 count +0x212, matched on +8/+0xC == settings
// +0x18/+0x1C; sub_1B3EB40, no entry = 1) && the progression entry's +0x11 (no entry = 1).
// InventoryItemSettings (class info 0x02A5CDE4, id 0xC69075AB, size 0x40; records 0x02A5CC18.., offset = byte at
// record+0x12 / 4, names from the AC4Tweaker dictionary): +8 ULCMode, +0xC DefaultPrice, +0x10 ResourcePrice,
// +0x14 Categorization (InventoryItemCategorization, vt 0x0270FB08: +0x18 Category (enum InventoryItemCategory),
// +0x1C SubCategory u32), +0x20 Rank, +0x24 InitialDefaultPrice, +0x28 ItemName (UIString), +0x30 ItemDescription,
// +0x38 Locked, +0x39 IsEconomicQuestItem, +0x3A Rechargeable, +0x3B Sellable, +0x3C StoreInInventory, +0x3D InitialLocked.
struct ToolEntry {
    uint64_t id; uint32_t settings; void* ent; int type;
    uint32_t data; uint8_t isNew, available;          // data 0: no entry, the reader's default (new 1, available 1)
    bool settingsLoaded; uint32_t category, subCategory, itemName; uint8_t locked, initialLocked, storeInInventory;
    int catAvail;                                     // category entry's available (+0x18), -1 = no entry (counts as 1)
};
// The repository's InventoryItemList (ESS+0x40 = repository +4, records 0x02A7F9B0: an array of
// Handle<InventoryItemSettings>, u16 count at +0x46): every item, not only the player weapons. Pure reads.
struct ListItem { uint64_t id; bool loaded; uint32_t category, subCategory, itemName; uint8_t locked, initialLocked; };
int AllItems(ListItem* out, int cap, int* total = nullptr);
// The InventoryItemList slot (ESS+0x40 array + 4 i) holding the handle of item id; nullptr if none. Slots of one id: the first.
const uint32_t* ListSlot(uint64_t id);
// The vtable of the first loaded PlayerWeapons template entity (b43ca37: 0x02710484 on both copies); 0 if none.
uint32_t LoadedWeaponVt();

struct ProgressionStats { uint32_t mgr, list; uint16_t count; uint32_t catList; uint16_t catCount; };
int PlayerWeaponEntries(ToolEntry* out, int cap, ProgressionStats* ps = nullptr);   // pure reads; 0 before Find()

// [Dev] FakeWeaponAnyItem: an item of the PlayerWeapons array, other than `exclude`, that has an entity handle but whose
// entity is not loaded here (so its WeaponType is unknown); 0 when none. Pure reads.
uint64_t OtherUnloadedWeapon(uint64_t exclude);

struct Stats { int state; uint32_t walked, pages, entities, weapons; uint64_t essId; };
Stats Get();

}  // namespace v2::engine::itemtable

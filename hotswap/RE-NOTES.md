# AC4Hotswap RE notes (AC4BFSP.exe 1.08, imagebase 0x400000)

Static evidence comes from IDA (my own copy of the idb, `D:\AC4-RE\ida-hotswap\AC4BFSP.exe.i64`).
Hash names come from the AC4Tweaker dictionary `D:\AC4-RE\ac4tweaker\hashes\Hashes.hl`.
**AC4BFMP.exe was not checked.** No absence claims are made here.

## Item data
- **PlayerProgressionManager** (PPM)
  - Pointer `[0x04DEEDDC]`, vtable `0x026AF650`, size 0x5A0. The plugin checks this vtable at runtime.
  - Field offsets come from the reflection descriptors of its class info:

| Offset | Field |
|---|---|
| +0x16C | `OutfitItemEntityBuilderMapping`: SmallArray of `{+0 Handle OutfitItem, +4 Handle CorrespondingEntityBuilder}` |
| +0x1FC | `CurrentPlayerOutfit` enum. Read by `sub_19FB120` (PlayerOutfitCondition), written in `sub_12F2C20`. |
| +0x208 | `InventoryItemCategoryDataRepository`. List at +0x20C. Each entry: +4 Categorization, +0x18 Available. |
| +0x214 | `InventoryItemDataRepository`. SmallArray at +0x218, count u16 at +0x21E. Each `InventoryItemData`: +4 Handle Item, +0x10 New, +0x11 Available. |

- **InventoryItemSettings**
  - Class info `0x2A5CDD8`, class id `0xBB96607D`, vtable `0x02710484` (checked at runtime), size 0x40.
  - Fields:

| Offset | Field |
|---|---|
| +0x14 | Categorization. +0x18 Category, +0x1C SubCategory. |
| +0x28 | ItemName UIString. +0 is the OasisLineID. |
| +0x38 | Locked |
| +0x3D | InitialLocked |

  - Category values (from `sub_15D6340`):
    - 2 = weapon (sub 2 machete, 7 dual swords, 26 gun)
    - 6 = upgrades
    - 9 = collectibles
    - 0x26 = outfit
    - 0x33 = ship part (sub 17 sail, 18 figurehead, 19 wheel, 13 harpoon, ...)
- **Names:** `LocMgr = [0x2AC2200]`, then `sub_6B1270(this=LocMgr, id, wchar_t** out, 0)` (thiscall, retn 0Ch). The game's own UI calls it the same way. The plugin does not free the returned string.

## Calls the plugin makes (game thread only)
| Call | Address | Signature / evidence |
|---|---|---|
| inventory add | `0x017F11E0` | `cdecl (HC** item, HC** owner, int n, 1, 0, 1)`. Same args as the game's call at `0x1B0AC01` (push 1,0,1,1). |
| inventory remove | `0x017F1440` | `cdecl (HC** item, HC** owner, int n, 1, 0)` |
| current world | `0x0054D4D0` | `cdecl ()` returns `[0x2AC1630]+0x50`. Note: `0x00550D80` returns this same World in its normal branch, **not** the player. Fixed in a later commit; the first build passed the World as the inventory owner. |
| player entity | `0x0070E810` | `thiscall (World*)`, World::GetPlayer, the same getter co-op v2 uses (`engine/scimitar/World.cpp`). |
| owner check | `0x012E7CE0` | `thiscall (PPM, HC** owner)`. This is the lookup `sub_17F11E0` runs first. Before calling add/remove, the plugin calls it with the player handle and refuses unless it returns the player. That avoids the add's other branch (`sub_1031940` -> `sub_1B19C80`). |
| make handle | `0x00A0BDE0` | `thiscall (0x4DD5FA0, idLo 0, idHi 0, obj)`, adds a ref. Released the engine's way: dec +4, then `sub_A094D0` when it reaches 0. |
| player rebuild | `0x012F2D30` | `stdcall (World*, char 1, info+36 or 0)`. The arguments match the outfit listener `sub_12F3140`, which passes `entity+0x5C` (the World) and `info = sub_17EB250(world)`. `sub_11C2BE0` passes `GetCurrentWorld()`. `WorldSpawnedCharacterInfos` (PPM+0x2F4, 48-byte entries) are keyed by world: `sub_12D5A70` compares entry+0 with the argument. Runtime guard: the call is made only if player+0x5C equals the current world. |
| game-thread pump | `0x016FAACD` | Human update, `8B 8E 08 01 00 00`. Same site as co-op v2 `core/tick.cpp`. Bytes are checked before patching. |

How an outfit is applied (static, **UNVERIFIED live**):
1. Inventory add dispatches to listeners (`sub_19DB2C0`).
2. Listener `0x14255C0` (PlayerProgressionCharacterData vtable `0x026C46B8`, slot at `0x26C46E0`) calls `sub_12F3140`.
3. For category 38, that function removes the other outfits, sets PPM+0xB4 to the mapped builder, and calls `sub_12F2D30(player, 1, ...)`, which is the player respawn request.

Weapons: it is **unknown** whether the add alone equips a weapon or only gives it. `PlayerProgressionCharacterData` +0x78 SelectedWeapon / +0x7C SelectedEquipment may be the select step. The customization thread found (statically) that the rebuild step `sub_195E320` loads the outfit builder with `sub_12F9C90` and the weapon templates with `sub_12FA080`. Those weapon templates are the items at PPM+0x23C, looked up in the table `[0x04E3C820]`. The **+Rebuild** button tests whether this puts a newly added weapon in hand (live check L3b).

Not used: the Debug menu callback "Give Player All Equipment" `0x1426100` is a stripped `nullsub_26`.

## Live test plan (not run yet: two AC4BFSP.exe from the Steam install were running)
Before you start: run `launch_hotswap_copy.ps1` (it refuses if any AC4 process is running), load a save, then press F11.

| # | Check | PASS / FAIL |
|---|---|---|
| L1 | Panel opens | PASS: the log shows `pump installed` and `[overlay] ready`, and the list fills with names in Outfits. FAIL: empty list, or `pump site ... holds`. |
| L2 | Wear an outfit that is not owned | PASS: within about 1 s the model changes, the log line has no EXCEPTION, and the panel's `outfit N` changes. FAIL: no model change, or a crash. |
| L3 | Equip a weapon (dual swords sub 7, gun sub 26) and the rope dart / blow darts | PASS: the item appears in the weapon selector or wheel. Note whether it is also drawn in hand. If it is only given, the next step is SelectedWeapon +0x78. |
| L3b | If L3 only gave the weapon: press **+Rebuild** on it | PASS: the weapon is drawn on Edward after the rebuild. |
| L4 | Ship tab: sail / figurehead | PASS: the Jackdaw's look changes (may need a ship respawn). Note the result. |
| L5 | Unlock everything, then open a shop | PASS: the items show as unlocked or buyable. |
| L6 | Panel closed | PASS: the game gets input and nothing is drawn. |

## Live run 2026-12-13 15:38-15:40 (own copy, build 8819ecc) and the fixes after it
- L1:
  - The panel opens and the names resolve. PASS (see `docs/live-20261213-panel.png`).
  - The PPM +0x218 repository has only **26 rows**: 6 ship parts plus 20 unnamed rows in categories 58-63. It has no outfits and no weapons.
- L4: `sub_12E7CE0(PPM, &handleOf(player))` returned 0, so the plugin refused (nothing was called).
- L3b: `sub_12F2D30(world 2E28D8C0, 1, FD0B7588)` ran. player+0x5C == current world (**proven live**). After the call the player object was new (3DBC96F0 -> 3D931410), which points to a real respawn. Edward's look did not change, because nothing new had been added.

Static, after the run (reflection dumps of the class infos):
- **The owner is the ProgressionCharacter handle, not the entity.**
  - `WorldSpawnedCharacterInfo` (0x2919F60, 0x30 bytes): +0 Handle World, +4 SmallArray<SpawnedProgressionCharacterInfo*>, +0xC Handle NarrativePlayerEntityBuilder.
  - `SpawnedProgressionCharacterInfo` (0x2919FC0): +4 Handle ProgressionCharacter, +8 CurrentSpawnedEntity.
  - `sub_12E7CE0` walks these rows and returns the entity at info+8. `ProgressionCharacterData` +0x40 is the ProgressionCharacterSelector, whose +0 is Handle ProgressionCharacter; `sub_17F1860` and `sub_12FA080` compare against it.
  - The plugin now passes `&info->ProgressionCharacter` (info+4), and only for the info where `sub_12E7CE0` returns the player.
- **Item list widened.** It now takes every reflected list of InventoryItemSettings handles:
  - the repository
  - OutfitItemEntityBuilderMapping (+0x16C)
  - each ProgressionCharacterData (+0x23C): GainedInventoryItems +0x20, LockedInventoryItems +0x28
  - PPM InitialGained +0xE8, Pending +0x78, ShipCabin +0xDC, UncollectedOnMap +0x200

  Each row keeps the address of a game-owned handle slot, which is what add/remove take.
- **Full catalogue: not reached yet.**
  - Lead: `EconomicSystemSettings` (class info 0x2AAC0C8, vtable 0x02729190, constructor 0x1C3F820, a MandatoryUniverseComponent) +0x3C `InventoryItemSettingsRepository` (0x2A7FA30).
  - That repository has +0x4 InventoryItemList (SmallArray<Reference>), +0x14 PlayerWeaponsInventoryItemSettingsEntities, and +0x9C InitialInventoryItemSettingsRepository.
  - I have not found how the game gets at the instance. The class id 0xC2F2E93E appears nowhere in the code as an immediate.
- **Owner, final choice.** The first choice is the player cell from `sub_12C20A0(PPM, &cell)` (thiscall, retn 4, adds a ref). The game calls it the same way at 0x12FEC81 (capture-plunder give), and co-op v2 `rewards::Grant` uses it live.
  - Statically, its normal path returns a PPM +0x230 PlayerProgressionCharacters handle, picked by `sub_17E6BB0`.
  - Fallback: the SpawnedProgressionCharacterInfo slot described above.
  - Either one is used only if `sub_12E7CE0` maps it to the player. The cell is released with the engine idiom.
- Leads, not used: the by-type add `sub_17F1310` -> `sub_19DB360` (co-op Grant; type = Category?) and the shop's by-settings add `sub_19DB2C0` in `sub_1B0E010`. The tool selector numbers from `sub_1310BF0` / `sub_13AB100` are not inventory types.

## Live run 2026-12-13 15:54–15:57 (own copy, build 48975f1)
- **Dump: 273 items** (it was 26).
  - Counts: 33 outfits (cat 38), 28 weapons (cat 2), 63 ship parts (cat 51), 10 upgrades, 90 collectibles.
  - The blowpipe is in a character's LockedInventoryItems.
  - The rope dart is not listed yet.
- **Outfit: PASS, seen on screen.**
  - The pirate captain outfit went through `add`. The owner was the cell from `sub_12C20A0`, and `sub_12E7CE0` returned the player.
  - CurrentPlayerOutfit went from 0 to 5.
  - The player entity was rebuilt by the game itself (3E2D3580 -> 4213B510).
  - Edward changed from the white-hood robes to the black-hood outfit: `docs/live-20261213-outfit-after.png`.
- **Sails and figurehead:** add accepted, no exception. Not looked at, because he was on land.
- **Ezio's swords + Rebuild:** add accepted and the rebuild ran with no crash. Not checked whether he holds them.
- The fallback owner (the spawned-info slot) was never needed.
- Save restored, hashes equal.

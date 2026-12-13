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

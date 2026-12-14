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

## Character skins (Adéwalé, Blackbeard, Anne Bonny, Mary Read, tribal assassin, Walpole): static study 2026-12-13
IDA on `D:\AC4-RE\ida-hotswap\AC4BFSP.exe.i64`. **AC4BFMP.exe not checked.** Field names come from the reflection
descriptors (entry: +4 name hash, +8 type hash, +0xE type, +0x10 u32 whose high half >> 2 is the offset), and the hashes
were resolved with the AC4Tweaker dictionary.

### How the game picks the player's builder: `sub_12F9C90` (the rebuild step), proven statically
1. Base builder: `WorldSpawnedCharacterInfo(world) +0xC NarrativePlayerEntityBuilder` (found with `sub_12D5A70`), when
   its object id (container +0xC/+0x10) is non-zero. Otherwise the caller's default.
2. Override, done by `sub_12E7BC0` (this = PPM): `PPM +0xB4 OverridePlayerEntityBuilder` (hash 0x9EBD765B, Handle<EntityBuilder>)
   replaces the base only when both of these hold:
   - the base builder's row in `PPM +0xB8 PlayerAttributesBuilder[]` has `+0xAC CanBuilderBeOverriden` set. The array's
     class info is 0x02AAD568 (CharacterAttributesBuilder subclass, 0xC0 bytes, with Age/Chest/Cape/Boots/... Selectors).
     Rows are matched by builder object id in `sub_12DD5E0`.
   - the override builder has a row of its own in that list.
3. The chosen builder is loaded by object id through the engine's async loader `sub_A2A6C0` (callback `sub_12CBE70`).
   It is cached in `[0x04DEEF94]` (the builder that co-op `puppet::OwnBuilderId` reads).

### The three routes
| Route | Code | Verdict |
|---|---|---|
| Outfit (what F11 uses now) | `sub_12F3140` writes PPM+0xB4 from the OutfitItemEntityBuilderMapping row | Works only for builders that have a PlayerAttributesBuilder row. An NPC builder put in +0xB4 is ignored by `sub_12E7BC0` (Edward is kept). Not usable for NPC skins without fabricating a row. |
| Mission action `ActionSetPlayerEntityBuilder` | vt 0x0269EC50 slot 22 `0x11CBCB0`: mode 0 `sub_11C2BE0`, mode 1 (reset) `sub_11C2C50`, both through `sub_11B76C0` | `sub_11C2BE0` first requires the builder to have a list row (`sub_12DD710`). It then writes either PPM+0xB4 (action byte +44) or the narrative slot (`sub_130B400`, which locks PPM+0x498 and writes WorldSpawnedCharacterInfo+0xC), and calls `sub_12F2D30(world, flags & 2, 0)`. |
| Narrative slot written directly | `sub_130B400(PPM, &worldHandle, &builderHandle)` then `sub_12F2D30` | Neither `sub_130B400` nor `sub_12F9C90`'s narrative branch checks the list. **Any** EntityBuilder id would be loaded (by the engine's own loader) and the player built from it. **UNVERIFIED** (runtime only): whether a builder made for an NPC gives a player Human the game can drive. Reset = the same call with the null handle (`0x04DD5F8C`), as mode 1 does. |

### Where the characters' builders are: NOT FOUND
- The exe has no data names for them.
- The dictionary only has `BlackBeardController` (0x41E5CCD3) and `AC2CHARACTERVOICE_Historical{Blackbeard,Adewale,Walpole}`.
- The builders are forge data. Two ways to get them: a forge file list (AnvilToolkit resources, none on disk), or a live read
  of a loaded NPC's builder (the Entity -> EntityBuilder link is not mapped yet).

### Wearable now, no new code (outfit map, 33 rows, dump of 2026-12-13)
- Named outfits: Mayan outfit (the nearest to a "tribal assassin"), Stede Bonnet's attire, Captain Morgan's redingote,
  Captain Drake's outfit, Haytham Kenway's overcoat, Templar armor, Edward the Legend, Altaïr, Ezio.
- The Assassin robes Edward starts in ("Edward Kenway's Robes") are the robes Edward took from Walpole in the story.
- 12 rows have no resolved name: sub 0 (x6), sub 14 (x1) and sub 21-25. Each has a builder. Wearing each one is how to
  find out what it is.

### Live test needed before a Characters tab (rule 9: the runtime-only fact named, PASS/FAIL first)
- Fact: does `sub_130B400` + `sub_12F2D30` with an NPC's EntityBuilder id give a working player?
- PASS: within 5 s, a new player Human; it walks, climbs and fights for 60 s; no crash; the reset (null handle) brings
  Edward back.
- FAIL: no Human, a T-pose or no control, or a crash.
- Control: the same calls with Edward's own builder id (`[0x04DEEF94]`): it must rebuild Edward unchanged.
- Needs first: one NPC builder id (for example Blackbeard while he is loaded in a Nassau scene).

### Characters tab (co-op build, 2026-12-13) — what is built, what is unverified

- Probe (`[Hotswap] CharacterProbe=1`): pass-through hook at `0x005FAC00` (bytes `55 8B EC 56 8B 75 0C` read from the exe,
  `ret 8` at `0x005FAC5B`, so `__fastcall(this, edx, Entity** out, selector)` matches). Return address `0x0046D928` is the byte
  after `call eax` (`FF D0` at `0x0046D926`) in `sub_46D8E0`, where selector = params+0x3C and the builder handle is
  params+0x4C; id = u64 at that container +0xC, kept only when the handle's object is the `this` builder. Other callers
  (our puppet build, other paths) are recorded without an id.
- Wear (`CharacterSwap=1`): `HeldResource(id, 0x01E57790, ask)` → refuse unless loaded and the object's vtable is
  EntityBuilder → `sub_130B400(PPM, &worldHandle, slot)` → release the world handle the engine way → `sub_12F2D30(world, 1, 0)`.
  Restore Edward = the same with the null container `0x04DD5F8C`. Control = Wear(`OwnBuilderId()`).
- UNVERIFIED live: every part. The test order is (1) Control on Edward's own id (expect: a rebuild, Edward unchanged),
  (2) Restore, (3) Blackbeard's id from the probe. FAIL signals: no `[Chars]` line, exception line, crash, or a player
  that does not respond to input.
- Names go to `<asi dir>\AC4Hotswap.characters.ini [Characters] Name=<hex id>` (the panel's Save button).

### Kamzik123's AC4BFCommunityPatches compared (2026-12-13)

Source: https://github.com/Kamzik123/AC4BFCommunityPatches @ 083a777, cloned read-only to `D:\AC4-RE\refs\AC4BFCommunityPatches`.
The repo has **no license file**. krys has the author's permission to use it (owner message, 2026-12-13). Credit stays in the code comments and the README.

| | Kamzik Cheats "Override outfit" | our outfit-item route (hs_game) | our route 3 (hs_chars Wear) |
|---|---|---|---|
| entry | builds an `ActionSetPlayerEntityBuilder` (ObjectBlockAllocator `0x00A201A0`), calls `sub_11C2BE0` (mode 0) | inventory add of an outfit item (cat 0x26) → listener `sub_12F3140` | `sub_130B400(PPM, &worldHandle, slot)` directly |
| slot written | action +0x2C (byte 44) = 0 → `sub_130B400` = the world's narrative builder (WorldSpawnedCharacterInfo +0xC) | PPM+0xB4 OverridePlayerEntityBuilder | the narrative builder (same as Kamzik) |
| list check | **yes**: `sub_11C2BE0` calls `sub_11B76C0` only if `sub_12DD710` (a PlayerAttributesBuilder row); IDA-verified 2026-12-13 | applied by `sub_12E7BC0` only if base row has CanBuilderBeOverriden and the override has a row | **none** (`sub_130B400` and `sub_12F9C90`'s narrative branch check no list) |
| rebuild | action +0x2D = 1 → `sub_12F2D30(world, (1 & 2) != 0 = 0, 0)` | `sub_12F2D30(world, 1, info+36)` | `sub_12F2D30(world, 1, 0)` |
| world handle | action +0x2E = 1 → its +0x28 WorldHandle | n/a | `sub_A0BDE0(0x4DD5FA0, 0, 0, world)`, released after the call as `sub_11B76C0` does |
| load | `LoadingThread::LoadFile`: refuses ids that no mounted forge holds (`sub_A07C30([0x04DD9268], [0x027F6CE0], id) == -1`), else `CreateReference` + `sub_A2A6C0` | engine | `puppet::HeldResource`; **now** the same forge check first (adopted) |

- IDA (AC4BFSP.exe only): `sub_11B76C0` at 0x11B77D2..D8: `push slot; lea ecx,[ebp-4]; push ecx; mov ecx, PPM; call sub_130B400`. So route 3's thiscall(PPM, &worldHandle, slot) is the game's own order.
- The 35 ids are all player outfit builders (they have to pass `sub_12DD710` there, live-proven by the mod's users, not by us). None is Blackbeard, Adéwalé, Anne or Mary.
  "Walpole" 30976163456 is a different id from "Walpole 1-3" (41248197853/65/59). UNVERIFIED whether it is the character's own body or Edward in Walpole's robes.
- Adopted: (1) the forge-presence check before any load ask. The engine's loader crashes on an id with no source; a typed or saved hex id could have hit that. (2) the 35 ids as a "Player builders" list in the Characters tab, and as `[Dev] CharacterWear=<name>`.
  (3) detection: tick.cpp names the module that already jumps out of 0x016FAACD (Kamzik's Cheats does), and hs_coop logs when CommunityPatches.dll is loaded.
- Not adopted: going through the ActionSetPlayerEntityBuilder object. It adds the list check, which the NPC character ids would fail. Route 3 writes the same slot without the check.
- Coexistence (UNVERIFIED, not run): both projects ship a `dinput8.dll` loader, so one install cannot hold both unchanged. If both are loaded, whichever patches 0x016FAACD second fails its expected-bytes check. Kamzik's core logs "expected ..., skipped"; our tick refuses, and the co-op is then off.

### Standalone next to AC4Main + AC4Weapons (D:\AC4-MAIN, 2026-12-13)

- Static scan of the installed ASIs (imm32 search for 0x016FAACD, 0x005FAC00, 0x00944D42, ±8): AC4Main.asi has none.
  AC4Weapons.asi patches 0x016FAACD (capstone, 0x10003620): `memcmp(site, 8B 8E 08 01 00 00)`, then `E9 rel32` + `90` to its stub.
  Its boot thread (0x100011A0) retries every 100 ms, 600 times (60 s), and gives up if the bytes are not the game's.
- So the standalone pump no longer patches at boot. A thread waits up to 5 s for a jump to appear at the site:
  `E9 xx xx xx xx 90` → chain (our pump, then `jmp` to the stub that was there); still the game's bytes → patch them; anything else → refuse and log.
  Plugins load in name order (AC4Hotswap before AC4Weapons), which is why it waits. No Human updates this early.
- Characters tab in the standalone: hs_chars now calls its host through `hs_env.h`. `hs_env_sa.cpp` repeats the v2 calls:
  CreateReference 0x00A0BE50, AddLoadTask 0x00A2A6C0 with sub_A3FB90 / sub_A3FBA0, cached builder [0x04DEEF94], entity +0xC8 / +0x60,
  and a 7-byte trampoline hook. The pump calls `hs_chars::Tick` at most every 10 ms.
- Overlays: AC4Main patches the dxgi swap-chain vtable and the dinput device vtables (its strings); ours does the same and chains, whichever goes second calls the first.
  F9 / F10 (AC4Main), L / P (AC4Weapons), Ctrl+F1..F12 (AC4Gfx; our F11 ignores the key while Ctrl is held). F11 is free in all three inis.
- UNVERIFIED live: all of the above.

## Weapon in hand + rope dart (2026-12-14, static; NOT run live yet)
Read in IDA (AC4BFSP.exe 1.08, own copy `D:\AC4-RE\ida-hotswap`). AC4BFMP.exe not checked.

| Address | What it is | How it is used |
|---|---|---|
| `sub_1310D00` | WeaponType → name (`Unarmed`, `Medium`, … `RopeDart` 25, `LeftHolsterPistol` 26, `ShotGun` 33) | Weapons tab "Kind" column. A weapon's SubCategory is its WeaponType (Categorization {2, WeaponType}; AC4Weapons survey). |
| `sub_1310B30` | WeaponType → AssassinSelectedWeapon: 1→2, 2→4, 3→3, 4→5, 5→7, 6→8, 7/8→9, 9→10, 13→6, 32→11, else 0 | "In hand" is offered only where this is non-zero. Pistols (14/26/30/31), darts and the rope dart map to 0. |
| `sub_16A1000` | thiscall(Human*, WeaponType, bool force), retn 8. Uses Human+0x108 statechart (state byte &7 == 1), maps via `sub_1310B30` and selects (`sub_13AB260`, `sub_13AAAF0`) | Called with force = 1. AC4Weapons calls it live. |
| `sub_16A11F0` | thiscall(Human*) → current AssassinSelectedWeapon | Read 1 s after the select: PASS if it equals `sub_1310B30(type)`. |
| `sub_169A430` | Human+0x10C iface vt+0x170: thiscall(iface, WeaponType) → slot (types 14/26/30/31 → vt+0x60, else vt+0x70) | The slot handle → weapon entity. WeaponComponent vt 0x027106A8, +0x30 WeaponType, +0x38 ItemSettings handle (AC4Weapons, live). |
| `sub_13905A0` | cdecl(Entity*) → Human* (component via vt+0x48, minus 0x10C) | |

The `PlayerProgressionCharacterData` +0x78/+0x7C "SelectedWeapon/SelectedEquipment" lead was not used. The class's reflection table at desc 0x0296DF28 does not list those fields by name (dump read, offsets up to +0x50). The game's own select call is the route instead.

**In hand** (`Op::Hold`):
1. If the type's slot has no entity built from this item, the item is given (`sub_17F11E0`).
2. It waits up to 4 s for the game to build the entity.
3. It selects the type.
4. It logs PASS or FAIL.

If the add does not build the weapon (the open L3/L3b question), it logs FAIL and suggests **+Rebuild** first.

**Rope dart.** The panel's item list now also reads the game's whole item list (EconomicSystemSettings `[0x04E3C820]` +0x40, as co-op `itemtable.cpp`). From it, it adds every weapon (cat 2) and the three rope dart items:
- `0x10DA4FB8E` ACGA_WR_Player-RopeDart (the tool)
- `0x9428E04C9` its pouch
- `0x329B20B6A` rope darts. AC4Weapons gave these live: "give rope darts: item 329B20B6A x3 … added".

**Give rope dart** (Weapons tab) adds the tool and the pouch once, and 3 darts. Rows whose settings are not loaded are skipped and counted.

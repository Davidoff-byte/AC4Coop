# Customization relay: the partner's sword, pistols, tools and ship on its puppet

Static RE 2026-12-13, `AC4BFSP.exe` 1.08 (imagebase 0x400000), IDA 9.3 on an own copy of the shared IDB
(`D:\AC4-RE\ida-custrelay\AC4BFSP.exe.i64`). Names from the PS3 debug ELF (`scimitar_final.elf`, DWARF; index
`bf-coop/ops/evidence/ps3_structs/`). Nothing was read on `AC4BFMP.exe`. No claim here was checked live. Each one is
tagged PROVEN (read in the IDB) or UNVERIFIED.

Goal (krys, 2026-12-12): each player's puppet shows that player's outfit, sword and pistols, plus the tools the test
save has not unlocked (rope dart, blowpipe) with their effects. The Jackdaw's look is relayed too.

| part | state |
|---|---|
| outfit | done: `PuppetLook=3` (s17 worked; journal lesson 149) |
| ship: sails, figurehead, wheel, upgrade parts | done: `PeerShipLook=1` default (ghost-appearance.md; S-appearance run 4 PASS). Not done: a test with two different ships. Both copies run one save, so this waits for own saves (D1). The ship item types (`sub_15D6340`: 0x33 subtypes 0-19) have no hull colour type. Nothing else needs relaying. |
| sword / pistols: who wears what | step 1 built: `PuppetWeaponItems` (this doc). It only measures. |
| sword / pistols on the puppet | step 2 built: `PuppetWeaponTemplates` (default 0). The table is found at run time by a read-only walk of the handle table (below). Not run live. |
| rope dart / blowpipe | shown on the puppet by step 2 when the partner wears one and its template is loaded here; dart effects: DartObserve measures where berserk/sleep apply (below); the apply on the owner and the projectile visual are not built |

## Weapon identity (PROVEN)

- WeaponType enum, string table `sub_1310D00`: 1 Medium, 3 Heavy, 4 Long, 7/8 Dual Wield, 9 Machete, 11 Hidden Blade,
  14 RightHolsterPistol, 15 Bow, 16 Throwing dagger, 18 Blowpipe, 19/20/21 Normal/Sleep/Berserk dart, 23 Gun,
  25 RopeDart, 26 LeftHolsterPistol, 27 Explosive, 30 LeftUpHolsterPistol, 31 RightUpHolsterPistol, 33 ShotGun.
  Live 2026-12-06: the test save wears 26, 7, 8, 30, 14 (two swords, three pistols).
- WeaponComponent (vt `0x027106A8`), reflection records at `0x2A5DExx` (offset = dword at record+0x10 >> 16, / 4):
  PickupOffset +0x20, WeaponType +0x30 (matches our live reads), WeaponDesc +0x34, **ItemSettings +0x38**
  (`Handle<InventoryItemSettings>`, type 0x12; the dtor `sub_19E16E0` releases it as a strong handle), SoundSet +0x3C,
  RangedWeaponProperties +0x50, OverrideAttachBoneID +0x54, Stats +0x58, UseOverrideAttachBone +0x5D.
- So the inventory item a worn weapon came from is the object id of the handle container at WeaponComponent+0x38
  (+0xC lo, +0x10 hi).

## Item -> weapon template (PROVEN layouts, path UNFOUND)

- InventoryItemSettingsEntity (class id `0x630FC49A` = crc32 of the name, size 0x10, no vtable; records at
  `0x2A7F8D0..`): +0 `Handle<InventoryItemSettings>`, +4 `Reference<Entity>` RefEntity, +8 `Handle<Entity>`
  HandleEntity, +0xC bool AlwaysLoaded.
- InventoryItemSettingsRepository (id `0x78623DE1`, size 0x24, vt `0x0271CF3C`, ctor `sub_1B1A580`, dtor
  `sub_1B16B30`, slot 7 `sub_1B13010` resets every element's RefEntity): +4 InventoryItemList, +0xC
  InventoryItemSettingsEntities (pointer array, u16 count +0x12), +0x14 PlayerWeaponsInventoryItemSettingsEntities
  (u16 count +0x1A), +0x1C QuestItemsTotalAmounts.
- EconomicSystemSettings (vt `0x02729190`, class info `0x02AAC0D4`, id `0xC2F2E93E`, size 0x108, ctor `sub_1C3C940`,
  clone `sub_1C2F2E0`). **Correction 2026-12-13 (second pass):** the repository is EMBEDDED at ESS+0x3C, not pointed
  to. ESS vtable slot 7 `sub_1C15400` calls `(ESS+0x3C)->vt[7]`, which is the repository's slot 7 `sub_1B13010`. Slot 14
  `sub_1C1CDD0` runs the repository post-serialization `sub_1B099D0(ESS+0x3C)`. A second repository (the initial one)
  sits at +0x60. So: entities at ESS+0x48 (u16 count +0x4E), player weapons at ESS+0x50 (count +0x56). The PS3 symbols name
  `EconomicSystemSettings::GetInventoryItemSettingsRepository`. It is inlined on PC.
- **How the game reaches the EconomicSystemSettings instance: NOT FOUND.** Method and coverage:
  - xrefs to the vtable: ctor + one data ref only.
  - xrefs to the class info: only the class list at `0x2AA75C4`. The factory beside it, `0x1C360D0`, builds class
    `0xE586297E`, not ESS.
  - byte search for the class id `3E E9 F2 C2`: 1 hit, the class info itself. No immediate in code, no property
    record names it.
  - byte search for `mov r,[r+3Ch]` followed by `movzx [r+12h/1Ah]` or `mov [r+0Ch/14h]`: 0 hits.
  - all 42 callers of the instantiate `sub_527BA0` read: none takes a template from this table.
  - read with no result: `sub_10D83F0` (two fixed templates from the settings global `[0x04DE6D48]`), `sub_12E7CE0`,
    `sub_12E7BC0`, `sub_17F11E0` (add item -> interface call `sub_19DB2C0`, service `[0x04E2705C]`), `sub_12F2D30`.
  - **UNPROVEN**, not negative. Next leads: the implementer of the `[0x04E2705C]` service (`AddWeaponToInventory`), or
    the PS3 code for `PlayerProgressionManager::IsInventoryItemEntityNotLoaded` (low_pc in the ELF; PPC disassembly).
- Ruled out as weapon spawners: EquipmentComponent `0x0271C868` (HUD records), `sub_1B0F650` / `sub_1B0B2F0` (save
  copies), `sub_13AAE40` / `sub_1310AA0` (selected-equipment queries), `sub_12F36C0` (pistol data), `sub_1459DD0` (grid
  minigame), `sub_544E90` (debris).

## Step 1: `[Coop] PuppetWeaponItems` (built, default 0; needs `PuppetLook`)

- Each copy reads its worn weapons once a second (`engine/gear` ReadWorn, now with `Worn::item` = the +0x38 id). It
  sends them as a second `kPuppetLook` record, fmt 2: `fmt u8 (2) | ver u32 | ni u8 (<= 8) | ni x (WeaponType u8,
  item id u64)`, on change and once a second. A build without this flag drops fmt 2: the fmt 1 parser returns on any
  other fmt.
- The other copy compares, per WeaponType, the partner's item with its own. It takes a reference of its own per id
  (`engine/puppet` HeldResource, vt 0 = any object; never a load request: lesson 150). The next tick it logs
  `[GearItem] partner P type T item X ours Y same S loaded here L vt V`.
- `[Stats] gearitem` every 10 s counts same, diff, loaded and notloaded.
- Nothing on the puppet changes. No new engine call: CreateReference `0xA0BE50` is already in `decomp/units.json` via
  engine/puppet.
- What it decides (UNVERIFIED until run):
  1. The item id is a stable data id: the same weapon gives the same id on both copies (`same 1` with an unchanged
     save).
  2. A weapon change shows up as `same 0` on the partner's copy.
  3. Whether the partner's item object is loaded on a copy that does not wear it (`loaded here`). Step 2 can only use
     items that are.

## Step 2: `[Coop] PuppetWeaponTemplates` (built, default 0; needs PuppetGear, PuppetLook, PuppetWeaponItems)

- **Finding the table at run time** (`engine/itemtable`). No static path names the ESS instance, so I find it in the
  engine's own handle table.
  - HandleManager static `0x04DD5FA0`: page descriptors at +0x98 (12 bytes each: entries, count, free head), u16 page
    count at +0x9E.
  - Entries are 20 bytes: object, soft, flags, u64 id (`sub_A0BBF0` inserts, `sub_A08810` inits a page; a free entry
    has object 0 and flag 0x4000000). A loaded entry has bit 31 set in its flags.
  - The walk reads 16,000 entries per game tick, in blocks of 512, with SEH-guarded reads. It looks for an object
    whose vtable is 0x02729190 and that has the repository vtable 0x0271CF3C at +0x3C.
  - On a hit it logs `[ItemTable] EconomicSystemSettings ... id ...` and takes one reference of our own by id
    (HeldResource; never a load). With no hit it logs that and walks again after ~30 s.
  - UNVERIFIED live that ESS is registered in the handle table at all; `[Stats] itemtable state=` shows it.
- **Lookup:** `TemplateOf(item)` searches the PlayerWeapons array, then the entities array, for the entry whose +0
  container id is the item. It returns HandleEntity's object if loaded, else RefEntity's, else null. It never loads
  anything (s18 crash).
- **On the puppet** (sync/avatar -> engine/gear Attach). A partner weapon whose item differs from ours, and whose
  template is loaded here, is instantiated from that template (`sub_527BA0`, as SmokeBomb_Spawn `0x01462DB0` does with
  its template). It keeps our weapon's bone and local for that type (same holster). Otherwise today's clone of our own
  weapon stays.
- **Partner-only types** (a rope dart or blowpipe the partner has and we do not): the template is instantiated hidden
  and not driven. It is posed and shown only when the partner's worn stream (PuppetGear=2, Apply) gives that type's
  bone and local.
- **Re-attach:** with this flag a new set of partner items changes `puppetlook::HashOf`, so the avatar rebuilds the
  partner's body, and with it the weapon clones (the existing look-rebuild path, at most every 15 s).
- Log lines:
  - `[Gear] peer P type T item X: template loaded here | in the item table, entity not loaded here | not in the item table`
  - `[Gear] clone of type T from the partner's template`
  - `[Gear] partner-only weapon type T: clone ... (hidden until ...)`
- UNVERIFIED: that a template's instance behaves like a worn weapon's clone (hierarchy at +8, father kind 0, our
  Drive), and how often a template is loaded on a copy that does not own the weapon (step 1's `loaded here`).
The PuppetWeapons mesh swap (Visual +0xC) did not change what was drawn (s-run 2026-12-12). Do not repeat it.

## Rope dart / blowpipe (RE notes; nothing built)

- Enums (PS3 DWARF):
  - AssassinSelectedEquipment: 4 RopeDart, 16/17/18 Blowpipe Normal/Sleep/Berserk darts.
  - HumanInventorySlotType: 21 RopeDart, 24 Blowpipe, 25-27 darts.
  - InventoryItemCategory: 32 RopeDarts, 34-36 dart kinds.
  - WeaponType: 18 Blowpipe, 19-21 darts, 25 RopeDart.
- Settings: `GamePlaySettings.BlowpipeSettings`; PlayerProgressionManager upgrades `SleepDartDurationExtraUpgrade` /
  `BerserkDartDurationExtraUpgrade`.
- Unlock = the item is in the player's inventory. The PS3 symbols have `CSrvPlayerInventoryAccess::AddWeaponToInventory`.
  On PC, add goes through `sub_17F11E0` -> the `[0x04E2705C]` service. Granting it needs the item's
  InventoryItemSettings object, which comes from the same repository as step 2. One RE task unblocks both.
- On the puppet: once unlocked, the worn blowpipe / rope dart are bone-attached weapons like the swords. PuppetGear's
  clones and step 1 cover them with no extra code.
- Use relay: throw, projectile, hit, and the sleep/berserk reaction on an NPC. The smoke bomb relay (`engine/smoke`,
  the reaction table slot `0x026DDB8C`) is the model. The effect on an NPC needs the NPC owner (host-authoritative NPC
  sync). Not designed further tonight.

## Fixes after the first unattended run (b82061b, 2026-12-13)

- The guest compared the partner's items at 150 s, but its own ids arrived only at 199 s. It logged `same 0` against
  `ours 0` and never compared again. Now:
  - before our first own read, a compare logs `same unknown` (counted as `unknown=`);
  - a change of our own set re-runs the compare for every peer;
  - PuppetWeaponTemplates acts only once our own set is known, and our own set is part of the rebuild hash.
- **Unattended weapon change** (`[Dev] FakeWeaponItemAt=N`, `FakeWeaponType=7`). N s after our first worn-weapon read,
  the item id we SEND for that type is replaced by another PlayerWeapons item of that type whose template is loaded
  here. It is logged as `[GearItem] FAKE: ...`. Our own player does not change, and no engine call is made.
  - The game's own inventory path was not used. `sub_17F11E0` (add) goes through an interface call (`sub_19DB2C0`,
    service `[0x04E2705C]`), and its argument meanings are not proven.
  - Equipping a different owned sword is a selection, not an add/remove, and its writer was not traced.
  - Calling unproven engine paths at a set time on an unattended rig risks a crash the run cannot diagnose.
  - So the fake covers the receiver side: detect, look up, instantiate. Step 1 already showed the sender's read of the
    real ids.

## Dart relay step 1: `[Coop] DartObserve` (built, default 0; a measurement)

The game code is read in IDA; nothing here has been seen live.

- **Hit side:**
  - BerserkParams (vt `0x0270B1F8`) slot 9 is `sub_1986CC0`. SleepParams (vt `0x026F0988`) slot 9 is `sub_1763900`.
  - Both are thiscall(params, body, ctx) with `retn 8` (`0x01986D60` / `0x017639A0`) and prologue
    `55 8B EC 83 7D 08 00`.
  - Each builds its behaviour (CLBerserk vt `0x0270DA10` size 0xE0, ctor `sub_19B8C60`; CLSleep vt `0x02710328`
    size 0x90, ctor `sub_19E4DD0`) and attaches it with `sub_197D230(params, body, behaviour, ctx, 1)`.
  - That is the same shape as the smoke daze `sub_163E5E0`, whose body argument (a2) and source handle (`[ctx+8]`) were
    confirmed in smoke run 2. Here the meanings of a2 and `[ctx+8]` are UNVERIFIED: the measurement shows them.
- **Built:** `engine/darts` puts observe-only hooks on both functions; each calls the original first.
  - `sync/darts` logs every apply with the body's guard NetId (sync/owned: ours, replica or unsynced) and whether the
    source is our player.
  - When our player caused it on a synced guard, it sends `kDartHit` (52) with the kind to every peer. The receiver
    logs whether that guard is a body there and whether it owns it. Nothing is applied.
  - New engine calls: none (hooks only). verify_signatures PASS, spine_gate unchanged from the base.
- **Step 2 (designed, not built):** the effect runs on the guard's owner. A dart hit on a replica on the shooter's copy
  goes to the owner, which applies it with the engine's own apply (`sub_1986CC0` / `sub_1763900`) on its body.
  - That needs a params object (data, alive for the session: the `params` pointer the hook logs) and a ctx whose
    `[ctx+8]` is a valid handle. The ctx layout is not mapped beyond `+8`.
  - Calling the apply with a hand-made ctx is an unproven engine call. Per the rules it is not used on an unattended
    timer: first a person-run test with a one-shot dev trigger, then the relay.
  - The guard's resulting state (berserk fight, sleep pose) reaches the other copies through the existing guard sync
    (GuardSim / statechart replication), which is not checked for these two states.
- **Visual side** (the partner's shot or throw, and the projectile, on the other screen):
  - The puppet already plays the partner's animations through the avatar anim relay. Whether the blowpipe and rope
    dart animations come through it is UNVERIFIED.
  - The dart projectile spawn was not found statically. PoisonDartEvent (vt `0x026F39B8`, size 0x10) is built only
    through the class factory (registration `0x029F8808` -> placement ctor `0x01797D50`); no code constructs it
    directly, so its poster is data-driven (an event table).
  - The rope dart: only the `ThrowRopeDartEvent` string (`0x026B6C80`); no reaction class. Classes read: map names with
    dart, berserk, sleep, rope, hang, tool, gadget, poison, projectile. UNPROVEN, not negative.
  - Next lead: the hook on `sub_197D230` callers is a dead end for visuals. Instead, hook the event factory for class
    PoisonDartEvent / ThrowRopeDartEvent, or read the blowpipe's `RangedWeaponProperties` (WeaponComponent +0x50).

### Test for DartObserve (needs a person to shoot: the test save has no blowpipe unlocked)

Flags on both: `Guards=2 GuardKeyBind=1 DartObserve=1`, plus the run flags.
1. Boot. PASS: `[Dart] observe on`. FAIL: `both reaction hooks refused`.
2. Host shoots a sleep dart and then a berserk dart at a synced guard.
   - PASS, host log: `[Dart] sleep applied 1 on body .. netId .. (ours|replica) source .. (our player) .. sent 1`, and
     the same for berserk.
   - PASS, guest log: `[Dart] peer ..: sleep on guard .. -> body here ..`.
   - Note which copy owns the guard: that is where step 2 would apply.
   - If `source` is not our player, `[ctx+8]` is not the shooter; note what it is (`params`, `source` pointers).
3. Control: smoke bombs and melee log no `[Dart]` lines. No crash on either copy.

## Unlocking the tools for the dart test: `[Dev] ToolUnlock` (built, default 0)

The game code is read in IDA (AC4BFSP.exe); none of it has been seen live.

- **The game's own unlock** is ActionSetInventoryItemSettingsAvailable (vt `0x02694BE8`).
  - Its apply, slot 22 `sub_10A84C0`, finds or creates the progression entry with
    `sub_116CB60([0x04DEEDDC] + 0x214, &settingsHandle)`.
  - It keeps the old values (undo is slot 23 `sub_10A8520`), then writes `+0x11 Available` and `+8/+0xC`. It may also
    call `sub_447E70(2,2,0)`.
- **The progression entry** is InventoryItemData (vt `0x0269B930`, size 0x14).
  - `+4` holds the Handle<InventoryItemSettings> container pointer. That is the same pointer as
    InventoryItemSettingsEntity `+0`, so an item-table entry maps to its progression entry by pointer equality.
  - `+0x10` is New (`sub_19C4960` sets it; a buy clears it in `sub_1B0E010`).
  - `+0x11` is Available.
- **The read-only lookup** is `sub_13B0AA0` (array at this+4, u16 count at this+10).
- **Readers of Available:**
  - `sub_19DC9A0` returns it for an object whose `+0xC` is the settings handle.
  - `sub_198E310` hides the entity of every entry whose Available is 0.
  - `sub_1484E50` restores Available/New from a saved list, so the value is saved.
- **UNVERIFIED:** that Available alone lets the player select and use the blowpipe or rope dart. The weapon selector's
  check was not traced. The item may also need to be in the player's inventory (the add path through `sub_19DB2C0` is
  not proven).
- **Built:** `ToolUnlock=1` logs every PlayerWeapons entry: item id, whether its entity is loaded, its WeaponType and its
  progression entry (New, Available).
  - `ToolUnlock=2` also sets Available on the existing progression entries of WeaponType 18-21 (blowpipe and its darts)
    and 25 (rope dart), once.
  - It checks the entry's vtable first. It creates nothing: `sub_116CB60` is not called.
  - A tool whose entity is not loaded is not recognised (its type is unknown). The list shows those as type -1.
  - This is saved progression state if the game saves: test saves only.
- **Projectile:** DartObserve also counts PoisonDartEvent builds through an observe-only hook on its placement ctor
  `sub_1797D50`, and logs the return address of the last build. That caller is the lead for the dart's spawn.
- **Animations:** the avatar relay sends the current action alias (layer 0 and the layer-1 overlay) with no weapon
  filter (`engine/avatar` CaptureLocal, `sync/avatar_wire`), so blowpipe and rope dart actions are sent. Whether the
  puppet's graph plays them is runtime-only; `keyRejects` and the `blocked` lines show it.

### Correction after the integrator's arm 0 (2026-12-13)

**What the run showed:** 86 PlayerWeapons entries: 6 loaded (types 7, 8, 14, 26, 30, 31) and 80 with no loaded entity.
Every entry, the worn weapons too, showed "progression 0, available 0".

**Re-read in IDA:**
- The game's readers do not use the read-only find `sub_13B0AA0`. `sub_1B09E40` (IsAvailable) and `sub_1B09EB0` /
  `sub_124E090` (IsNew) use `sub_116CC80`.
  - `sub_116CC80` returns a static default InventoryItemData when an item has no entry.
  - That default holds `word 257` at +0x10 (New 1, Available 1).
  - So **no entry means available**. "available 0" was our own default for a missing entry, not the game's.
  - The list layout and the match key were right; the list most likely just holds no entries for those items. The new
    line logs the list's count to prove it.
- **IsAvailable** `sub_1B09E40(settingsHandle)` requires both:
  - the category entry's +0x18. That list is [0x04DEEDDC] `+0x208` (array `+0x20C`, u16 count `+0x212`), matched on
    `+8/+0xC` == settings `+0x18/+0x1C` by `sub_1B3EB40`; no entry counts as 1;
  - the progression entry's +0x11 (no entry counts as 1).
- **So Available is not what keeps the blowpipe from a new player.** ToolUnlock no longer writes; 2 now behaves like 1.
- **InventoryItemSettings** (class info `0x02A5CDE4`, id `0xC69075AB`, size 0x40). The reflection records are at
  `0x02A5CC18..`, with the field offset = byte at record+0x12 / 4 and names from the AC4Tweaker dictionary:
  - +8 ULCMode, +0xC DefaultPrice, +0x10 ResourcePrice;
  - +0x14 Categorization: InventoryItemCategorization, vt `0x0270FB08`, records `0x02A5CE10..`, with +4 Category
    (enum InventoryItemCategory) and +8 SubCategory, i.e. settings +0x18 / +0x1C;
  - +0x20 Rank, +0x24 InitialDefaultPrice, +0x28 ItemName (UIString), +0x30 ItemDescription;
  - +0x38 **Locked**, +0x39 IsEconomicQuestItem, +0x3A Rechargeable, +0x3B Sellable, +0x3C StoreInInventory,
    +0x3D InitialLocked.
- **UNVERIFIED:** what keeps the tools unusable. Candidates are settings Locked (+0x38; its readers are not traced yet)
  and the tool simply not being in the player's inventory (the add path `sub_19DB2C0` is unproven).

**Built:**
- `ToolUnlock=1` logs one line per entry: entity, type, whether the settings object is loaded, category, subcategory,
  ItemName id, Locked / InitialLocked / StoreInInventory, the progression entry (or "none (default)") and the category
  entry.
- It adds one line per (category, subcategory) group with the WeaponTypes of its loaded members, so the unloaded tools
  can be told apart by group.
- A summary line gives the progression list's pointer and count, and the category list's.

### The inventory type of an item (2026-12-13, static; for the tools' unlock)

- The repository's records (`0x02A7F9B0..`, class id `0x78623DE1`):
  - +4 InventoryItemList: an array of `Handle<InventoryItemSettings>`;
  - +0xC InventoryItemSettingsEntities, +0x14 PlayerWeaponsInventoryItemSettingsEntities, +0x1C QuestItemsTotalAmounts.
- **The inventory "type" that `engine::rewards` Grant / Count take is the settings' Category (+0x18):**
  - the buy path `sub_1B0E010` tests the bought item's settings `+0x18` for 51 and 56;
  - ActionSavePirates (`sub_1B49500`) grants type 56 (crew) and reads its count and max with the same number.
  - UNVERIFIED for categories other than 1 and 56.
- **Two adders:**
  - by type: `sub_17F1310` -> `sub_19DB360`. This is engine::rewards::Grant, live-proven in S-rewards. Its owner is
    `sub_12E7CE0(*0x04DEEDDC, &cell)` with our player's cell from `sub_12C20A0`, not a plain player entity handle.
  - by settings handle, as a shop buy does: `sub_1B0E010` -> `sub_19DB2C0(&inv, frame, count, &settingsHandle, 1, 0, 1)`.
    Not proven; never called by us.
- **A separate tool enum** (string table `sub_1310BF0`, the debug "TOOL" field; the player's current tool from
  `sub_13AB100`): 0 Nothing, 1 Pistol, 3 Bow, 4 RopeDart, 5 Smoke Bomb, 6 Poison Darts, 7 Throwing Knife, 8 Trip Mine,
  9 Snare, 10 BaitEntrails, 11 BaitSalt, 12 HorseWhistle, 13 Money, 14 AppleOfEden, 15 Health Object,
  16/17/18 Blowpipe Normal/Sleep/Berserk Dart, 19 Treasure Map, 20 Shotgun, 21 Firecrackers. It is not the inventory
  type (Money is 13 here, reales are 1 there).
- **Built (reads only):** each `[ToolUnlock] group` line now ends with `inventory count C max M`. These come from
  `engine::rewards::Count` / `Max` with the group's Category, the same engine calls S-rewards ran; `?` means refused.
  A tool group with max > 0 and count 0 is a candidate for a Grant. Nothing is granted.

### ToolUnlock run on 01c5a1f (integrator, bc8de58, one copy, 2026-12-13)

- **Summary:** 86 PlayerWeapons entries, 80 unloaded, 25 locked, progression entries 0. The progression list count is
  26 (hotswap: ship parts and categories 58-63), so "no entry = available" holds. The category list is empty.
- **Category 2 is every weapon.** Subcategory = WeaponType (7, 8, 14, 26, 30, 31, 9 machete). Category 35 has 2 entries
  of one item, initialLocked; category 32 has 1, initialLocked. These are candidates for the blowpipe and the rope dart,
  by elimination only.
- **Settings Locked does not block use:** the worn type-31 item reads locked 1.
- **FAIL:** Count and Max were refused for every category (`?0`). The step that refused is not known; `01c5a1f` did not
  log it. S-rewards ran Count at sea. On foot, the owner lookup `sub_12E7CE0` walks [0x04DEEDDC] `+0x2F4` (48-byte
  entries, each with a list of objects whose vt+0x24 matches the cell) and may find nothing. UNVERIFIED.
- **Now:**
  - each group line ends with `(steps c/m)`: 0 ok, 1 no player cell (`sub_12C20A0`), 2 no owner entity
    (`sub_12E7CE0`), 3 no inventory handle (`*(*(ent+0xE8)+0x1C)`), 4 the inventory call returned 3;
  - ToolUnlock also lists the whole InventoryItemList (ESS+0x40, u16 count +0x46): one `[ToolUnlock] list cat X sub Y`
    line per group, with item and name ids, so the darts (consumables, not in PlayerWeapons) can be found.

### ToolGrant: add the tool candidates by item (person-attended; built, default off)

- **The game's add by item:** `sub_17F11E0(&settingsSlot, &cell, count, a4, a5, a6)`, cdecl, plain `retn` at `0x17F126B`.
  - It looks up the owner with `sub_12E7CE0(*0x04DEEDDC, cell)`, then calls `sub_19DB2C0(slot, ...)` on that owner's
    inventory. With no owner, it falls back to a ship path (`sub_1031940` -> `sub_1B19C80`).
  - `sub_1B0AB50` calls it as `(slot, cell, 1, 1, 0, 1)`, but only after `sub_17F1030(slot, cell)` (has item) returned 0.
    `sub_17F1600` calls it for a reward list's by-item entries.
  - The slot is a pointer to a `Handle<InventoryItemSettings>` slot, as in InventoryItemList (`ESS+0x40` + 4 i).
- **Live (hotswap thread, 2026-12-13):** with the cell from `sub_12C20A0` as owner, this path added an outfit, and the
  worn outfit changed. Swords and sails were accepted with no crash, not yet seen.
- **Built:** `[Dev] ToolGrantKey` (a virtual key, default 0) and `[Dev] ToolGrantCat` (default 35; 2 is refused).
  - Each press goes over every loaded InventoryItemList item of that Category that our inventory does not hold
    (`sub_17F1030`). It adds each one once, as `sub_1B0AB50` does, and at most once per item id per session (16 cap).
  - Log: `[ToolGrant] item .. have B -> add .. -> have A`, then a press summary.
  - It runs only on a key press, never on a timer.

### Test for ToolUnlock (unattended, one copy is enough)

`[Dev] ToolUnlock=1`, plus `PuppetWeaponTemplates=1` (the item table).
1. PASS: `[ToolUnlock] 86 PlayerWeapons entries: unloaded .., settings not loaded .., locked .., progression entries ..
   | progression list mgr .. count C, category list .. count D`.
   - C = 0 confirms the "no entry = available" reading. C > 0 with progression entries 0 means the match key is wrong:
     report it.
2. PASS: `[ToolUnlock] group cat X sub Y: N entries, L loaded (types ...), K locked` lines.
   - The group that holds loaded types 7/8 is the swords; 14/26/30/31 are the pistols.
   - A group with no loaded member, holding about 1 + 3 entries, is the blowpipe and its darts by elimination; 1 entry,
     the rope dart. That is unverified until a person sees it.
3. Record which entries have `locked 1`. If the tools are exactly the locked ones, Locked is the next thing to trace.
4. Each group line ends with `inventory count C max M (steps c/m)`. Record the step numbers. PASS: no `?` and steps 0/0.
5. PASS: `[ToolUnlock] InventoryItemList (ESS+0x40): N items, N read, G groups` with N > 86, and the `list cat` lines.
   Record the groups other than category 2 with their counts: the darts should be one group with a count (unless the
   save has none). (old 4:) The sword and pistol groups show count >= 1. Record the counts of the groups with no loaded member.

## Loading the partner's weapon template (designed; no load call enabled)

The integrator's run of `6a8f802` found 5 loaded entities out of 86 player weapons on each copy. So step 2 usually falls
back to the clone, because the partner's sword is not loaded here. Read in IDA (AC4BFSP.exe) 2026-12-13:

- **The game loads gear at every player build.** `sub_195E320` (the rebuild step) calls `sub_12F9C90` (the builder
  load our PuppetLook=3 already copies) and then `sub_12FA080(&characterHandle)`.
- **`sub_12FA080`:**
  - It finds the character entry in [0x04DEEDDC] `+0x23C` (u16 count `+0x242`) whose `+0x40` is that handle.
  - It copies the entry's item list (`+0xC4`, count `+0xCA`; `sub_1453E20`).
  - For each item it finds the InventoryItemSettingsEntity in the PlayerWeapons list of the ESS at **[0x04E3C820]**
    (`0x012FA15B`: `mov edi, [0x04E3C820]; lea eax, [edi+50h]`; `sub_1C1CF70`).
  - It takes the entity handle with `sub_1B04B30`: AlwaysLoaded (`+0xC`) ? RefEntity (`+4`) : HandleEntity (`+8`).
  - It records the id in the entry (`+0xD4`, `sub_4B9F50`).
  - A loaded handle is kept with `sub_144A940(entry, &handle)`: a strong reference (+8 count) in the entry's list at
    `+0xCC`.
  - For a handle that is not loaded, it raises the entry's pending count (`+0x560`) and queues
    `sub_A2A6C0(0, sub_A3FB90(), sub_A3FBA0(), idLo, idHi, &off_27F3F90, sub_12CBEB0, entry, 0, 1, 0)` by that id.
    The callback `sub_12CBEB0` runs `sub_144A940` on the loaded handle.
- **So the game itself loads a weapon template entity by id through the same queue call as the builder load.** The
  builder load ran safely in s17. The mesh load that crashed in s18 (lesson 150) asked for a mesh, a sub-object the game
  never loads by id there.
- `sub_A2A6C0` wraps `sub_A29AF0`. Its last argument (the game passes 0) asks for the fast path; the 10th (the game
  passes 1; our builder ask passes 0) goes to `sub_A29730`. Its meaning is unread.
- **Also found:** the ESS instance is the global [0x04E3C820]. `engine/itemtable` now reads it there first (vtable and
  repository vtable checked) and walks the handle table only as a fallback.

**Design (`PuppetWeaponLoad`; built 2026-12-13, default 0, see below):**
1. When the partner's item is in the table but its entity is not loaded here, take the entity id the game's build would
   load (`itemtable::LoadIdOf`, as `sub_1B04B30`).
2. Take our own reference to it (engine/puppet Held, never released).
3. Queue one load with the game's own argument list: arg 6 = our slot instead of `&off_27F3F90`, no callback, and arg
   10 = 1 as the game passes. At most one ask per id and one per few seconds. Only an id the item table names.
4. When the reference becomes loaded, step 2's template path uses it on the next attach.

UNVERIFIED:
- that our reference keeps the entity alive (the game keeps it with a strong reference in the character entry);
- that a weapon loaded outside a build is safe to instantiate on the puppet.

Per lesson 150 and the coordinator's rule, it gets built and enabled only for a person-attended run.

**Built now (pure reads):** when the partner's item is in the table but not loaded here, the `[Gear] peer ...` line
adds `the game's build would load entity X (AlwaysLoaded a, sub_12FA080), not asked`. An unattended run collects the
ids the attended run would load. The `[ItemTable]` line shows `from [0x04E3C820]` when the global is used.

### `[Dev] FakeWeaponAnyItem` (test rig)

The Havana test save loads only the default sword and pistols, so `FakeWeaponItemAt` found no other loaded weapon of
type 7 or 14 (integrator run). With `FakeWeaponAnyItem=1`, the sender falls back to any other PlayerWeapons item whose
entity is not loaded here but has an entity id (`itemtable::OtherUnloadedWeapon`). Its WeaponType is unknown, because
the type is read from a loaded entity. It is sent in the FakeWeaponType slot. Both sides stay read-only; the receiver
loads nothing.

Flags. Both copies: `PuppetGear=2 PuppetLook=3 PuppetWeaponItems=1 PuppetWeaponTemplates=1`, plus the run flags. Host
only: `[Dev] FakeWeaponItemAt=60 FakeWeaponType=7 FakeWeaponAnyItem=1`.
- Host PASS: `[GearItem] FAKE: FakeWeaponAnyItem: item B, its entity not loaded here (WeaponType unknown)`, then
  `[GearItem] FAKE: type 7 item A sent as B`.
- Guest PASS, within about 2 s: `[GearItem] partner .. type 7 item B ours A same 0`.
- Guest PASS, at the next attach: `[Gear] peer .. type 7 item B: in the item table, entity not loaded here (our own
  kept); the game's build would load entity Y (AlwaysLoaded a, sub_12FA080), not asked`. The puppet keeps the clone of
  our own sword.
- Control: types 8, 14, 26 and 30 stay `same 1`. No crash, nothing loaded, no `[Gear] .. template loaded here` for B.

## Live test for step 2 (after step 1)

Flags on both: `PuppetGear=2 PuppetLook=3 PuppetWeaponItems=1 PuppetWeaponTemplates=1`, plus the run flags.
1. Within ~60 s of load, each log has `[ItemTable] EconomicSystemSettings ... entities N, player weapons M` with N,
   M > 0. FAIL: `handle table walked ... no EconomicSystemSettings`. Also watch for frame hitches during the walk.
2. Host changes its sword. PASS: after the guest rebuilds the host's puppet (<= 15 s), the guest's log has `[Gear]
   peer .. type .. item ..: template loaded here` and `[Gear] clone of type .. from the partner's template`, and on
   screen the host's puppet carries the host's new sword (not the guest's).
   If it says `entity not loaded here`, that is not a failure of the code: the template was not loaded on the guest.
3. No crash context; the puppet's weapons still follow its hands through draw and sheath (PuppetGear=2).

Unattended variant of test 2 (no human): on the host only, `[Dev] FakeWeaponItemAt=60 FakeWeaponType=7`.
- PASS, host log: `[GearItem] FAKE: type 7 item A sent as B`.
- PASS, guest log within ~2 s: `[GearItem] partner .. type 7 item B ours A same 0`.
- PASS, guest log within ~15 s: `[Gear] peer .. type 7 item B: template loaded here` and `clone of type 7 from the
  partner's template`. A screenshot of the host's puppet on the guest shows a different sword than the guest's own.
- Not a failure of this step: `FAKE: no other loaded weapon of type 7`, which means no second sword is loaded in the
  save. Try `FakeWeaponType=14` or `26`.
- Control: types 8, 14, 26 and 30 stay `same 1`.

## Live test for step 1 (two windows; the coordinator runs it)

Flags on both copies: `PuppetLook=3 PuppetWeaponItems=1` (keep the run flags `CoordGate=1 SaveFollow=0
SwapKeepsWorld=1 SwapHidePuppet=1`). Same save on both.

1. Load in, both on foot, near each other, 60 s. PASS: each log has `[GearItem] self` lines (5 types: 7, 8, 14, 26, 30)
   and `[GearItem] partner` lines for the same 5 types with `same 1`. FAIL: `same 0` with an unchanged save (the id is
   not a stable data id: step 2's key is wrong).
2. Host changes its sword at a store or chest (or its pistols). PASS: within 2 s the guest's log has a `[GearItem]
   partner` line for that type with `same 0` and the new item id, and the host's own `[GearItem] self` shows the same
   id. Write down `loaded here`.
3. Control: guest changes nothing. Its own `self` ids are unchanged through step 2.
4. No crash context in either log; `[Stats] gearitem` shows `rx > 0` on both.

### Test for ToolGrant (person-attended, one copy, a backed-up save)

1. Back up the save. Set `ToolGrantKey=121` (F10) and `ToolGrantCat=35`, with ToolUnlock=1 and PuppetWeaponTemplates=1.
   Load, stand on foot, focus the game.
2. Control: before the press, open the weapon selector or inventory and note whether a blowpipe or rope dart is there.
3. Press F10 once.
   - PASS: `[ToolGrant] item ... have 0 -> add ... called -> have 1` for each item, plus `[ToolGrant] press 1: category 35, N
     items`. The game keeps running.
4. Look at the selector and inventory again. Note what appeared: a blowpipe or rope dart, an equip button, ammo.
5. Press F10 again. PASS: every item reads `granted already this session`.
6. Repeat with `ToolGrantCat=32` in a fresh run.
7. FAIL: a crash, `have 0` after the add, or nothing new in the selector. Send the log either way.

### ToolGrantAt: unattended trigger (2026-12-13, coordinator's exception to the no-timer rule)

- **Trigger:** `[Dev] ToolGrantAt=N` runs the ToolGrantKey press once, N s after this copy first reads the
  InventoryItemList. It uses the same code, the same once-per-item guard and the same log. Use it on a restored save
  copy only.
  - The exception stands because the hotswap thread live-proved `sub_17F11E0` with the cell owner.
- **Selector read:** the player's current tool and weapon, as the debug HUD `sub_15F6D00` reads them
  (`0x15F6D29..0x15F6D47`: `h = sub_6F5F70(entity)`, then `sub_13AAE40(&h, &weapon)` and `sub_13AB100(&h, &tool)`;
  thiscall, `retn 4`, 3 = no implementor).
  - Logged before the press, after it, and 5 s after.
  - Tool numbers are those of `sub_1310BF0`: 4 RopeDart, 16-18 Blowpipe darts.
- **Not found:** a per-tool availability read for the selector. Its interface (`[dword_4DF2A08+0x35]`) has slots
  +4 (2 arguments), +0x10 and +0x14 with unknown meaning. UNVERIFIED, not called.

Recipe (unattended, one copy, a restored save copy):
1. Flags: ToolUnlock=1, PuppetWeaponTemplates=1, ToolGrantCat=35, ToolGrantAt=20, ToolGrantKey=0.
2. PASS lines:
   - `[ToolGrant] item list read (N items): the press runs in 20 s`, then `[ToolGrant] ToolGrantAt 20 s: press`;
   - `selector before: current tool T ... weapon W`;
   - per item: `have 0 -> add (sub_17F11E0 ...) called -> have 1`;
   - `selector after`, `press 1: category 35, K items ..., A added`;
   - `selector 5 s after`;
   - the game keeps running for 60 s more.
3. FAIL: a crash, `have 0` after the add, or `no player owner`.
4. Capture: one game-window frame about 10 s after the press with the weapon or tool selector open (hold the selector
   input), or the inventory screen, if the rig can. Otherwise a plain frame on foot.
5. Repeat in a fresh run with ToolGrantCat=32.

## 2026-12-13: co-op focus (krys: "focus on the coop stuff"); ToolGrant parked at 5f85ee2

### `[Coop] PuppetWeaponLoad` (built, default 0)

- **The game's ask, read again** at `sub_12FA080` `0x012FA3D7..0x012FA3F5`:
  `sub_A2A6C0(0, sub_A3FB90(), sub_A3FBA0(), idLo, idHi, &off_27F3F90, sub_12CBEB0, entry, 0, 1, 0)`.
  `off_27F3F90` is a slot that holds the null container `0x04DD5F8C`, so the game takes the handle through the callback.
- **Ours** (`engine/puppet AskWeaponEntity`): the same call with our own reference slot in place of `&off_27F3F90`, as
  the builder ask did (s17), no callback and no context, then the same `0, 1, 0`.
  - The first call only takes our reference (never released).
  - A later call asks, once per id ever, at most every 5 s and 8 per session.
  - Then it reports `waiting` until the object is in our slot.
- **avatar:** the gear is attached again every 5 s, 12 times at most, while a partner template is asked for or
  loading. When the object arrives, it is used as the template only when its vtable equals that of our own loaded
  template of the same type. Otherwise it is logged and not used.
- **Risk:** run s18 crashed inside `sub_A2A6C0` for a mesh id (lesson 150). This asks for an entity id the game itself
  asks for. UNVERIFIED live.

### `[Dev] PeerShipLookDropLast` (host only, test rig)

- PeerShipLook was never shown with a visibly different ship, because both copies run one save. With N > 0 the host
  sends its look without its last N group-tag keys.
- The selector lists the base tags first, then each owned upgrade's GroupTags. So the guest builds the host's ghost
  without the host's newest N upgrades.
- The host's own ship and the save are unchanged. The `[Look] keys dropped` line names the dropped keys. Which part each
  one selects is UNVERIFIED.

### Combined co-op recipe (two copies, restored save copies, crash capture on)

Both copies: PuppetGear=2, PuppetLook=3, PuppetWeaponItems=1, PuppetWeaponTemplates=1, PuppetWeaponLoad=1,
PeerShip / PeerShipLook=1 (defaults), plus the run flags (CoordGate=1 SaveFollow=0 SwapKeepsWorld=1 SwapHidePuppet=1).

Host only: [Dev] FakeWeaponItemAt=60, FakeWeaponType=7, FakeWeaponAnyItem=1, PeerShipLookDropLast=4.

A. Outfit (PuppetLook=3, already live-proven)
   - PASS: `[Avatar] puppet of peer .. spawned` on each copy, and the partner's outfit on its puppet.
   - Frame: each copy's view of the partner's puppet, on foot, within 5 m.
B. Partner's sword (PuppetWeaponLoad)
   - Host PASS: `[GearItem] FAKE: FakeWeaponAnyItem: item B ...` and `FAKE: type 7 item A sent as B`.
   - Guest PASS, in order:
     - `[WeaponLoad] peer .. type 7 item B entity E (AlwaysLoaded a): reference taken`;
     - `[WeaponLoad] peer ..: re-attach 1`, then `... : load requested (sub_A2A6C0 ...)`;
     - then `waiting`, or `arrived in our slot P (vt V; our own template vt W): template attach`;
     - and `[Gear] clone of type 7 from the partner's template P`.
   - FAIL: a crash (send the dump and the last `[WeaponLoad]` / crumb `weapon entity ask` lines), or `waiting` through all
     12 re-attaches.
   - Note: `not used (vtable differs ...)` is a result, not a crash. Record V and W.
   - Frame: the guest's view of the host's puppet with the sword drawn (or holstered), close-up, after `template
     attach`; plus one before it as the control.
C. Jackdaw look (PeerShipLookDropLast)
   - Host PASS: `[Look] PeerShipLookDropLast 4: sending 13 of our 17 keys`, the `[Look] keys dropped` line, and
     `[Look] send ... test 104`.
   - Guest PASS:
     - `[Look] partner .. n 13 hash H`, then `[Look] rebuild peer ..`;
     - `[Look] ghost readback peer .. n 13 (or 14) ... partner H ... match 1 ownMatch 0`.
   - FAIL: `selector ... refused`, `match 0`, or a crash.
   - Frames: at sea, the guest's view of the host's Jackdaw (side-on, sails up, within 100 m), plus the guest's own
     Jackdaw from the same angle. The difference is in the parts of the 4 dropped keys.

### Count/Max step 2 on foot (d86457e run, toolunlock2; parked)

- Every Count and Max read `steps 2/2`: `sub_12E7CE0(*0x04DEEDDC, &cell)` returned 0 for the cell from `sub_12C20A0`.
- The same owner lookup runs first inside the hotswap thread's add `sub_17F11E0`. When it returns 0, `sub_17F11E0` does
  not fail: it takes its second branch, `sub_1031940(cell, &x)`, then x vt+0x50, then
  `sub_1B19C80(ESS-like +4, slot, count, a4, a5)`. That is a ship/other owner path (`0x17F1233..0x17F1263`).
- **So "the add was accepted" does not show that `sub_12E7CE0` found an owner.** The outfit change may have gone
  through the second branch. To tell them apart, the hotswap thread should log `sub_12E7CE0`'s return value next to its
  add. UNVERIFIED either way.
- InventoryItemList: 1334 items in 121 groups. Category 32: 2 items (`329B20B6A`, `10DA4FB8E`); category 35: 1 item
  (`78BAE2610`). All three are locked and initialLocked.

### b43ca37 S-sea-ai run (build 2038ec5; host 9016, guest 27020): findings and fixes

1. **Guest crash at 0x00539D6E** (~444 s, at sea, PropCacheGuard on).
   - Stack: `00539D6E <- 0053EF8D <- 006CBEB6 <- 006CDE9E <- 013F88F1 <- 01422397 ...`.
   - `013F88F1` is in `sub_13F8850`, the state-4 counterpart of the guarded release `sub_13EE7A0`. Its only caller is
     `sub_1422350` (`0x01422392`).
   - It takes the same cached `+0xB0` component through `sub_13EE710` and calls `sub_6CDE90(1)` on it (`0x013F88EC`).
     That leads to `sub_6CBE00`, then `sub_53ED50(*(*(comp+0x7C)+0x134))`, then the fault.
   - This is the known 0x00539D6E family (S-sea-aboard 5, S-board 2, S-rewards 2) through the path the guard did not
     cover.
   - **Fix:** PropCacheGuard also detours `0x013F8850` (prologue `55 8B EC 83 EC 5C`) and clears `+0xB0` in state 4, as
     for the release.
   - No sign it was caused by PeerShipLookDropLast. The ghost had been built once, at 191 s (`rebuilds=0`), 250 s
     before the crash.
2. **Outfit: "look incomplete" every 15 s.** The partner's builder id is our own (one save, one outfit), so
   `engine/puppet Build` uses our builder and leaves `used.builder` false (`puppet.cpp:228`). `lookFull` stayed false.
   - **Fix:** complete also when `look.builderId == OwnBuilderId()`.
3. **Sword: the fake did fire on the host** at 172 s (`[GearItem] FAKE: ... 0000000781541318`). The guest received it
   at 166 s.
   - The guest's `[Gear] peer 0 type 7 item ..1318: in the item table, entity not loaded here` had no load id:
     LoadIdOf's picked handle (`AlwaysLoaded ? +4 : +8`) had id 0 on the guest.
   - **Fix:** LoadIdOf falls back to the other handle of the same record. UNVERIFIED that it names the same template.
   - The arrival check now compares against any loaded PlayerWeapons template's vtable (`0x02710484` on both copies).
     At sea our own worn items read 0, so the "own template of the type" check would have refused.
4. **Jackdaw: PASS in the logs, both directions.**
   - Guest 191 s: `ghost readback peer 0 ... n 14 ... setHash 80C1EDD3 partner 80C1EDD3 (n 13) own CF429517 match 1
     ownMatch 0`.
   - Host 187 s: the same, for peer 1.
   - The first ghost was built after the look arrived, so no rebuild was needed (`rebuilds=0`).
   - The visible difference has to come from the frames at 191 s or later.

### 4417f89 S-sea-ai run (build 4efefb3, PASS, no crash): the sword template

- **The load worked.** Guest: `reference taken` (173 s), `load requested` (178 s), then `template loaded here` (183 s).
  So the item table's own handle was filled: our reference and the table's handle are one container, or the game
  loaded it by id.
- **But the instantiate of a template gives no `+8`.** `sub_527BA0` (vt+0xC clone) on the item-table template
  (vt `0x02710484`) returned an object with no `+8` hierarchy component, and our type-7 clone was lost: 4 clones.
  - The host showed the same for a template loaded from the start (`peer 1 type 7 item ..04F3: template loaded here`,
    then `instantiate gave no entity`). It is the template path itself, not the load.
  - A template is never added to a world, which may be why it has no hierarchy. UNVERIFIED.
- **Fix:**
  - The clone is always made from our worn source (it has the hierarchy, bone and local).
  - The template's visual mesh container replaces the clone's, with the same assignment by hand as the PuppetWeapons
    mesh path (`[Gear] clone of type T: the partner's template P mesh M set (ours O)`).
  - With no visual, or a mesh not loaded, our clone stays as it is (`... (ours O kept)`).
  - Partner-only types (no worn source) are no longer instantiated: that object had no hierarchy and was never freed.

### `[Dev] ShowPartnerAt` / `ShowPartnerSecs` (test rig)

- The rig captures only each copy's own camera. With N > 0, from N s after the puppet's first spawn and for S s
  (default 20), the partner's puppet is posed 3 m in front of our player, facing us. The pose comes from our player's
  matrix at `+0x10` (as `gear` reads entity globals), turned 180 degrees.
- Only the pose here changes; nothing is sent. It does nothing aboard a ghost ship.
- **The ship look** still needs a frame with the host's Jackdaw in view. No camera path is proven in v2 (none in the
  repo). A camera hook needs its own RE: the player camera component and its target.

### c697c62 run (on foot, build 1665209): sword mesh set; [Show] not in view

- **Sword:** guest `[Gear] clone of type 7: the partner's template 31FD0BF0 mesh 00000007A95A0718 set (ours
  00000007F1ED55E8)`, always 5 clones. The host logged `is ours` (correct).
  - Whether the drawn sword changes is not yet seen. On 2026-12-12 a mesh-id set did not change what was drawn. The
    set here happens before `AddEntity`, like that one.
- **[Show]:** the puppet did move. Guest `[Pose] pup` target, actual and applied all read (100.761, -73.822): our
  position (103.761, -73.822) minus 3 m along x, because row 2 = (-1, 0). But no frame showed it.
  - So matrix row 2 is not the direction the camera looks. Our forward axis is UNVERIFIED.
  - **Now:** the window is 40 s (ShowPartnerSecs default 40) and cycles +row 2, -row 2, +row 1, -row 1, 10 s each.
    The puppet keeps our own rotation. Each placement is logged with both rows, so the frame that shows the puppet
    names the axis.

### Outfit relay speed (krys 2026-12-13: "takes a minute")

Measured in the live pair `phase1_log_14292` (guest, changed outfit) and `phase1_log_28044` (host). The clocks are each
copy's own; the host time is the shared one.
- Guest 66.2 s: local player swap, builder 2C0A3FCE0 -> 99A958CD7. Guest 66.5 s: `[PLook] self ver 2`, sent.
- Host 72.5 s (host time 3 ms after the send): `[PLook] partner 1 ver 2 ... builder 99A958CD7`.
- Host 74.9 s: `removed (look changed)`, rebuilt with `builder 0 load asked 0`. The 15 s rebuild gap since the last
  build ran out. That build only took our reference: `Held` never asks in the call that takes it.
- Host 89.9 s (+15 s): `look incomplete`, rebuilt with `load asked 1`, still not loaded.
- Host 104.9 s (+15 s): rebuilt with `builder 1`. The new outfit shows **32.4 s after the record arrived**, and up to
  about 47 s when the record comes right after a build.

Change (no new flag; PuppetLook=3 behaviour):
- `engine/puppet BuilderReady(id, ask)` runs every tick while the partner's look differs from the built one. It takes
  our reference in the first call and asks in the next (`AddLoadTask_Callback`, as before, once per id).
- The body is rebuilt when the builder is loaded, at least 2 s after the last build. It is also rebuilt after 10 s of
  waiting, with what is here, as before.
- An incomplete body whose missing part was the builder is also rebuilt within 2 s of its loading. Other incomplete
  retries keep the 15 s gap.
- The sender reads its own look every 0.25 s (was 1 s) and sends on change.
- New line: `[PLook] peer N: rebuild X s after the look arrived, builder ready / not loaded yet (10 s waited)`.
- Expected: record + builder load (unmeasured; one load) + at most 2 s. UNVERIFIED live.
- Crash safety unchanged: the builder is used only through our own reference (s16), and SwapHidePuppet is untouched.

### Guest crash 008AF868 (krys live 2026-12-13, guest log 14292, dump AC4BFSP.exe.14292.dmp)

- **Where it faulted:** eip 0x008AF868 in sub_8AF860, a walk of a draw item's command list (entries {u32 kind, u16 size
  +4, u16 offset +6}, called from sub_85AEA0 0x0085AF37).
  - The draw item is at 0x33749590, and its list pointer (+0x14) holds 0x000B000A. The dump bytes there are an
    ascending u16 run 0004 0005 ... 0033: the item's memory was freed and reused. This is a use-after-free.
- **What was being drawn:** the faulting frame's stack holds (0x421AC048, 0x4092D137) and its draw record (edi 210E8530)
  holds 0x41.
  - These match the type-8 clone 0785D4C0: its +0x50 position is (421AC048, C2905325, 4092D137), and its source
    bone is 65 = 0x41.
  - That clone had the partner template's mesh set by hand at 385.2 s (`clone of type 8 ... mesh 7F1ED55E8 set
    (ours 9CCB97871)`).
- **Timing:** the crash came 22 s later. No player swap and no builder change was logged after 385.2 s.
- **Cause, UNVERIFIED:** our hand set of the clone's Visual +0xC container. Unknown: whether the clone holds its own
  count on the old container. Our InterlockedDecrement on that old container (Ezio's sword) could drop its count to
  what the game then frees on a weapon change, while the clone's draw data still uses it.
- **Fix:**
  1. `PuppetWeaponMeshSwap` (default 0) gates the template mesh set.
  2. The old container is no longer counted down by us, in either hand-set path (a leak at worst).
  3. Our worn weapons' (type, mesh) set is read every 0.1 s. A change holds the puppets 3 s like a player swap, so
     their clones are made again from the new weapons. New line: `[Avatar] our worn weapons changed (N now),
     puppets held 3 s`. An F11 weapon give changes weapons with no player swap.
- **look incomplete:** guest 85/100 s and 261/276 s, host 90/105 s. That is two per new partner outfit: the old slow
  path (reference, then load ask, then built), not a regression. 9469138 replaces it.

### What a weapon mesh is, and how the game sets one (static, AC4BFSP.exe)

- **Visual component layout** (vt 0x01E7F568):
  - +0x8 its entity.
  - +0xC the mesh container, counted at +8 in the low 24 bits; freed through sub_A0C160 when the count reaches 0.
  - +0x10 the **render object**, the thing that is drawn.
- **Destructor** (vt[7] sub_8768E0): releases +0xC (the Visual holds its own count), then destroys +0x10 (vt+0x1C).
- **Visual::SetMesh** sub_87D470 (thiscall, Handle*, retn 4 at 0x0087D523):
  1. If the new mesh object differs from the current one: unregister +0x10 (sub_871C90), destroy it (sub_A1E800),
     and set +0x10 to 0.
  2. Count the new container up, exchange it into +0xC, and count the old one down (sub_A0C160 at 0).
  3. sub_876920 rebuilds +0x10 from the mesh: mesh vt+0x48(&+0x10), then render object vt+0x34.
  4. sub_87BDE0, then vt+0xC0.
- **Game pattern** sub_538440, through the thunk sub_87E4D0, which has 20 callers:
  1. Construct the Visual (sub_876800).
  2. Get the container by id: c = sub_A0BE50(byte_4DD5FA0, 0, id).
  3. SetMesh(&c).
  4. Release its own count on c.
- **Why the hand set failed:**
  - It changed +0xC only. +0x10 stayed the render object built from our own mesh, so the drawn sword never changed
    (2026-12-12).
  - Our count-down on the old container gave away the Visual's count. The old render object's mesh was then held only
    by our own worn weapon, and an F11 give freed it under the clone: guest crash 008AF868, a freed draw item.
- **Now:** engine/gear `SetMesh(vis, container)` calls 0x0087D470, unit 0087D470, for both partner-mesh paths. We do no
  counting of our own: the container stays held by the template, or by our HeldResource reference.
  - Still behind PuppetWeaponMeshSwap=0. UNVERIFIED live.

## Where we stopped (2026-12-13 15:30Z, paused by krys until the engine SDK is built)

Branch `feature/customization-relay`, last code commit 986ee77. Everything is pushed to fork, and nothing is merged into rewrite/v2.

**Proven live**
- Outfit relay is fast. The coordinator reports about 2 s on 9469138; before, it was 32-47 s on the 15 s rebuild gap. I
  have not read that run's logs myself.
- Crash fixes:
  - PropCacheGuard on 0x013F8850 (4417f89): crash 0x00539D6E not seen again.
  - Look-incomplete loop fixed.
  - LoadIdOf fallback.
- Jackdaw look relay: readback match 1 / ownMatch 0 both ways (PeerShipLookDropLast run). The partner's ship is not yet
  seen on screen.
- Guest sword mesh lookup: the template mesh is found and set, 5 clones (c697c62 logs).

**Built, not verified on screen**
- PuppetWeaponMeshSwap=1 (986ee77). The partner's sword is set on the clone through the game's Visual::SetMesh
  0x0087D470, which rebuilds the render object. The draw and no-crash checks are pending.
- e42b8ad: our worn-weapon change holds the puppets 3 s (F11 give).
  - Crash 008AF868 is analysed: a use-after-free from the old hand set. The fix is not yet run.
- [Dev] ShowPartnerAt (fcfa4c4): 4 placements of 10 s each, to find which matrix row is our forward axis. Not run yet.

**Parked**
- ToolGrant (5f85ee2; ToolGrantKey/Cat/At): Count/Max is refused on foot (sub_12E7CE0 returns 0). The rope dart / blowpipe
  unlock is not done.
- Dart effects apply: not started.
- Kamzik's AC4BFCommunityPatches lead (permission given). Use it to cross-check outfit swap ids, the attach-slot record
  and the refcount functions against our addresses. Verify each in IDA and credit Kamzik in CREDITS.md.

**Next steps when resumed**
1. Live: PuppetWeaponMeshSwap=1, ShowPartnerAt=60, F11 sword give on both copies. PASS: the "mesh .. set" line, a frame
   showing the partner's sword, and no crash.
2. Fix the [Show] placement to the axis that the frame names.
3. A camera path to view the partner's Jackdaw, so the ship look is seen on screen.
4. Character skins (Adéwalé, Blackbeard, Walpole ...) for the F11 panel. krys asked for them; not started here.

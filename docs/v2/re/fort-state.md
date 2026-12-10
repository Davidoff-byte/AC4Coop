# Fort state: what a fort is made of, who writes it, what can be set on a copy (2026-12-10)

Static only. IDA 9.3, `AC4BFSP.exe.i64` (session 61ba513f) and `AC4BFMP.exe.i64` (session 09149f18); nothing in either IDB
changed. Reflection layouts from `ops/tools/cidump.py --static [--scan]` (the "S" column there marks designer/serialized
fields; it is not "static"). Builds on `docs/v2/design/forts.md` (s2, s6, s7), `ops/evidence/fort-*-2026-11-20.md` and
`sandbox.md` (O1/O4); facts from those are cited, not re-derived. Tags: VERIFIED = decompile/disasm/bytes read this
session; PRIOR = verified in a cited doc; UNVERIFIED = inference.

## Question
Every piece of state that makes a fort (towers, their health/destroyed state, the fort's hostile/captured state, guards
and commander, map icon, save record): where it lives, who writes it, how to read it on any copy, which parts are code
and which are data, whether a copy can be SET to the host's state through engine setters, and what AC4BFMP.exe has.

## Findings

### F1. Open-world forts are FortTowerManager + GcLNavalTowerACGA, driven by data; GcLNavalFort is a separate code path
- Live forts carry a `FortTowerManager` component (vt 0x02722048, ci 0x02A911C0, 0xF0) and N `GcLNavalTowerACGA` (vt
  0x026F7AC0, ci 0x02A020C8, 0x4F0); no `GcLNavalFort` was found at the SW fort or Dry Tortuga (PRIOR, forts.md s4).
- `GcLNavalFort` (vt 0x026FD400, ci 0x02A18520, 0x3D8) has its OWN capture code (VERIFIED): state routine `sub_18A3300`
  (one caller, state thunk `sub_18A3400`) waits on a timer (+0x308..+0x31C), then `sub_18A25B0(fort,0)` hides
  `IntactFortEntities` (+0xB8), `sub_18A1670(fort,1)` shows `DestroyedFortEntities` (+0xC0) (both toggle components via
  `sub_714080`), sends statechart event `dword_2ABE8CC`, and posts accomplishment **AAE_NavalFortCaptured (enum 530 =
  0x212)** through `sub_1135B40(530,0)` (0x018A337C). The enum table entry is at 0x0296227C (`0x212, crc 0xD6E653D6`).
  Which content uses GcLNavalFort: UNVERIFIED (not the two forts scouted).

### F2. Towers: health, death, disabled, state (code; per copy; reset on spawn)
- Health `+0x16C` (CurrentHealth). Writers in 0x017C0000-0x01810000 (VERIFIED, regex sweep mov/movss/fstp/lea
  `[reg+16Ch]`): ctor zero 0x017F3279; clone `sub_17E9260` 0x017E958F; **spawn/reset = settings max** `sub_17FC230`
  0x017FC4A1 (`+0x16C = settings(+0x138)->+0xCC`; reached only from state thunk `sub_17FCA10`); damage `sub_17DEA00`
  0x017DEA8E. So a tower that streams in starts at full health: health is not saved.
- Damage `sub_17DEA00(tower, dmg)` (VERIFIED): `h = min(h - dmg, max)`; if `h <= min (+0xD0)`: statechart event
  `dword_4E1ACCC` to the tower (`sub_A014A0`, 0x017DEA53), a notify through the tower entity's coordinator
  (`ent+0x5C -> +0x8F4`, `sub_1067630`), and `h = min`. Called only from `sub_17E5DF0` (1 xref), which is called only
  from the NavalFortEvent handler `sub_17FA3D0` (2 xrefs: kind 4 at 0x017FA45D, kind 3 at 0x017FA572).
- Destroyed state enter `sub_17E97D0` (state thunk `sub_17EEF40`, VERIFIED): disables components (`sub_714080(0)`),
  `+0x2E4 IsInConflictWithPlayer = 0`, **`+0x2E3 IsFortTowerDisabled = 1`** (0x017E987A), stops the conflict
  ("FIGHT_FORT_STOP"). Other `+0x2E3` writers in 0x017C0000-0x01C00000 (VERIFIED, text search): init clear
  `sub_17DDBF0` 0x017DDC14 (thunk `sub_17E4A80`), clone `sub_17E9260` 0x017E9531.
- FortTowerState = the tower statechart's active-state bitset, not a field: `sub_17DE930(tower, state)` tests bit
  `desc[+0x42]` of `tower+0x40` for 7 state descriptors (0x029FC29C .. 0x029FC8D4); **state 6 = destroyed**. Readers:
  the manager update `sub_1BA0500` (0x01BA0558), the data condition FortTowerStateCondition's test `sub_1746E70`
  (0x01746E93; enum at cond+0x2C), and `sub_196C7A0` (VERIFIED xrefs, 3).

### F3. The manager: destroyed and friendly flags (code; runtime only)
- `FortIsDestroyed +0x83` set by `sub_1BA0500` when every runtime tower (`+0x2C`, count `+0x32`) is null or in state 6;
  on the 0->1 edge: `sub_1B94F10` (random-chance NavalFortEvent kind 19 VO), `sub_1B6FCB0`/`sub_1B6FD00` (clear two
  timers, +0x3C/+0x40) (VERIFIED). No data write here: the data sees it through the towers' states / its own
  conditions. After the 7th tower both copies drop the manager and towers within ~6 s (PRIOR, S-forts run 4/6).
- Target params `+0x60` (TargetType: 0 PlayerShip, 1 None, 2 Faction; +0x64 FactionsToTarget) written only by init
  `sub_1B9B230` (vt slot 0x027220E8; copies InitialTargetParams +0x48, clears +0x83) and `sub_1B9B3E0` (PRIOR, forts.md
  s6). Captured test `sub_1B84CC0` (VERIFIED decompile): false when type 0, or type 2 with the player's faction
  listed, or any runtime tower's `+0x3B0` likewise; else true. Readers (5 xrefs, VERIFIED): `sub_12295A0`,
  `sub_1235600` (AAE_PlayerOwnedNavalFortSunkShip 0x2C4), `sub_1573690`, tower target test `sub_17E6310`, range VO
  `sub_1B94710`.
- **`DestroyAllTowers` = `sub_1B94670(mgr)`** (VERIFIED decompile; thiscall, no args, 1 caller `ActionFortTowerManager::
  Execute` case 4): for each runtime tower with an entity (`+0x174`), allocate a NavalFortEvent (`sub_1082950`), set
  TowerEntity (+0x38) to the tower entity's handle (`ent+0xC8`), kind +0x40 = 4, post to the bus (`sub_128C890` ->
  `sub_649FE0`). Kind 4 in `sub_17FA3D0` = `sub_17E5DF0(tower, health - min)`: the normal death path above.

### F4. The capture after the towers (data)
- Live chain (PRIOR, forts.md s7, owner save): defences down -> officers (3 Templars) -> war-room door -> Commander kill
  -> cinematic, autosave, world map -> a NEW FortTowerManager with 3 towers, friendly, on the capturing copy. The
  pre-capture manager is gone (not re-targeted). So "captured" selects which data spawns; the exe has no commander,
  capture or "fort owner" setter for open-world forts (PRIOR negative forts.md s6; re-confirmed F7 below).
- Engine pieces the data drives (all data-built objects): `ActionFortTowerManager` (Execute `sub_17F8BF0`: case 2
  SetTargetParams -> `sub_1B9B3E0`, case 4 DestroyAllTowers -> `sub_1B94670`), `ActionFactionSet`, `ActionFactionStatus`,
  `ActionDataLayer` (Execute thunk `sub_1C895D0` -> `sub_1C7C860` -> data-layer setter `sub_606B50(dataLayerMgr
  dword_2AC1E08, layerHandle, on)` -> `sub_6061D0`, which writes `DataLayerStates` and wakes dependents),
  `ActionMapIconLocation`, `FortTowerStateCondition`, `DataLayerCondition`. Which of these a fort uses: data
  (UNVERIFIED).

### F5. Save: there is no fort record; the capture persists through generic containers (which one: UNVERIFIED)
- Save root `AssassinSaveGameData` (ci 0x02ABA0F0, 0x548, 19 fields, VERIFIED reflection): NarrativeMissionHistory
  +0x18, SideMissionHistory +0x48, CurrentMission, World, PlayerPortal, AnimusDatabase, **MapIconData +0x84**
  (MapIconSaveData), MapFog, Messaging, UITutorial, PresentEmails, PresentReward, Accomplishment (+0x520),
  GameStats (+0x528), CommunityChallenge, **PlayerProgSaveData +0xBC** (PlayerProgressionSaveData), snapshot + delta,
  FleetSaveGameData +0x1E0. No field is fort-typed.
- The containers that can hold a capture: (a) SideMissionHistory -> MissionGroupSaveData -> MissionSaveData (Mission
  handle, steps `MissionStepSaveData{Step, Succeeded, IsCheckpoint}`), (b) MapIconSaveData -> WorldItem{WorldID, Icons}
  -> MapIconSaveDataItem{KeyObjectID u64, KeyIndex, IsEnabled/IsInterior/IsBlinking/IsFogged/IsKnown, ImageIndex},
  (c) PlayerProgressionSaveData -> ProgressionCharacterData.GainedInventoryItems (AC-style world flags),
  (d) Accomplishment/GameStats (counts only). `DataLayerStates` is a runtime member of `DataLayerManager` (+0x10), not a
  field of the save root (UNVERIFIED whether another path saves it).
- The save-load path that restores a captured fort: NOT located. The FortTowerManager init (`sub_1B9B230`) and tower
  spawn (`sub_17FC230`) read only designer data (Initial* / settings), so the restore is the data choosing the
  friendly manager entity on load from one of (a)-(c). The live autosave right after the Commander's death (PRIOR s7)
  is consistent with (a) (a mission step saved); not proven.

### F6. Map icon (code fields, data-set values)
- `MapIconFort` (vt 0x026C3A88, ci 0x0296EE88, 0x60) = MapIcon + `+0x50 PlayerAtLocation`. MapIcon `+0x2C` bitfield
  decoded from the reflection packing (VERIFIED, `packed & 0x3FFFF >> 5` = bit): 0 IsEnabled, 1 ForceVisible,
  2 IsManualPosition, 3 UseEntityPosition, 4 UseEntityRotation, 5 IsInterior, 6 IsBlinking, **7-9 ImageIndex** (setter
  0x01047D30 = `xor/and 0x380`, VERIFIED disasm; getter 0x007EF900), 10 HideIfFogged, 11 HideIfUnknown,
  12 MapIconSettingsInert, 13 IsZoneWithIcon, ..., 19 UseKeyEntity, 20-21 KeyType, 24 HasIcon, 25 AllEntitiesInert,
  29 IsPermanent. `+0x4C` States byte (IsActive bit 0, IsUpdatable bit 1, ...).
- **Correction to forts.md s6/s7:** the logged flags 0x23081009 (Dry Tortuga, (2577,348)) vs 0x23081809 (hostile forts)
  differ only in bit 11 = HideIfUnknown; ImageIndex is 0 in both. It is not ownership. The settings handle (+0x20)
  differs too (two MapIconSettingsData); whether a capture swaps it: UNVERIFIED (s7 saw no change mid-capture).
  The save stores per icon key exactly the bits above plus ImageIndex (F5 b).

### F7. Guards and commander
- Spawned by data (spawn specs / Domino spawning), keyed in the mod by spawn keys (engine/spawnkey.cpp, owned.cpp).
  `GcLLocalOfficer` (ci 0x028FD778) is the bribable official (Level1-4Bribe, interact Dominos), not the fort commander
  (VERIFIED reflection 13/13). No commander class/archetype in either exe (PRIOR negative, forts.md s6). Respawn of
  guards before/after capture: data (UNVERIFIED). Cross-copy identity: spawn key when both copies run the same spawn
  (O7 in sandbox.md: depends on story state; UNVERIFIED for forts).

### F8. AC4BFMP.exe: no forts (see N1).

## Fort-state table
| field | where | writer (VA) | reader / how to read on any copy | setter usable on a copy |
|---|---|---|---|---|
| tower health | ACGA +0x16C (f32); clamp settings(+0x138)->+0xCC max, +0xD0 min | `sub_17DEA00` (damage), `sub_17FC230` (spawn=max), ctor 0x017F3279, clone `sub_17E9260` | read the float; towers via manager +0x2C/+0x32 | post NavalFortEvent kind 3 (damage) or kind 4 (kill) -> `sub_17FA3D0` (mod: fort.cpp Post) |
| tower destroyed | statechart state 6 (`tower+0x40` bitset) + `+0x2E3`=1 | event `dword_4E1ACCC` from `sub_17DEA00`; enter `sub_17E97D0` | `sub_17DE930(tower,6)`; byte +0x2E3 | kind-4 post, or `sub_1B94670(mgr)` for all |
| fort destroyed | FortTowerManager +0x83 | `sub_1BA0500` (all towers null/state 6); init clears `sub_1B9B230` | byte read | follows from the towers (no direct setter needed) |
| hostile / friendly | mgr +0x60 TargetType, +0x64 factions; tower +0x3B0 | `sub_1B9B3E0`, init `sub_1B9B230` | `sub_1B84CC0(mgr)` (thiscall, bool) | `sub_1B9B3E0(mgr, {type, factions}, interrupt)` (mod: fort.cpp:321) - runtime only |
| player in range | mgr +0x81 | manager update | byte read | none needed |
| hit counters | mgr +0x3C hits, +0x40 damage | `sub_17FA3D0` player-ship extras | read | none (local stats) |
| GcLNavalFort captured | fort +0xB8/+0xC0 swap, statechart | `sub_18A3300` (+ AAE 530) | only where a GcLNavalFort exists (`sub_11D9380`) | none called directly (state code) |
| captured (persistent) | save: mission history / map-icon item / inventory flags (F5) | data actions + save writer | the friendly manager existing (census) | NONE in code; only the data chain (Commander kill) |
| map icon look | MapIconFort +0x2C bits, +0x20 settings, +0x50 PlayerAtLocation | data / map icon manager | read bits (F6 decode) | ImageIndex setter 0x01047D30 (cosmetic, not saved by us) |
| data layers | DataLayerManager (`dword_2AC1E08`)+0x10 states | `sub_6061D0` via `sub_606B50` | `sub_5FAD50` | `sub_606B50(mgr, layer, on)` - which layer a fort uses: UNVERIFIED |
| guards / commander | spawned entities (data) | spawn system | mod spawn keys | kill replay only (Guards=2); no capture setter |

## Recipe: make a guest's fort equal the host's
Identity: key a fort by its FortTowerManager entity (mod census position today; better the entity's ObjectID via
`GetObjectID` 0x009F0B50, UNVERIFIED that it matches across copies for data-spawned entities). The host is authority.
1. Towers alive (host): keep the hit replay (Forts=1, VERIFIED live, S-forts run 6 PASS). Add a periodic host snapshot
   `{fort key, per-tower health, disabled}`; on the guest a tower that is destroyed on the host but alive here gets a
   kind-4 NavalFortEvent (same post as fort.cpp:182-197 with +0x40 = 4); a guest tower that is lower than the host's is
   left (no heal setter except respawn).
2. All towers down on the host (+0x83 = 1 or the manager left): guest calls `sub_1B94670(mgr)` (thiscall `void(void*)`,
   game tick). This is the engine's own DestroyAllTowers; its data then removes the defences as natively (UNVERIFIED that
   the data reacts identically to kind-4 deaths; S-forts showed it for kind-3 deaths).
3. Captured on the host (census: a friendly manager at the fort): the guest has either (a) the same friendly manager
   (its save also captured): nothing to do; or (b) a hostile manager: `sub_1B9B3E0(mgr, {type 1 None or 2 Faction},
   0,0, interrupt 1)` (built: FortCapture). This makes towers spare players for the session; it is undone when the fort
   streams back in (init `sub_1B9B230`). Re-apply on each census sighting (today only once per session).
   (c) To make it persistent on the guest, the guest's own chain must run: replicate the Commander's death (kill sync) so
   the guest's data plays the capture and autosaves. No engine setter writes the save. Under D1 own saves (sandbox O1)
   step 3 should be off: a capture belongs to the save that earned it.
4. Map icon, guards' faction, friendly tower set (3 towers) follow only through step 3c. Do not poke ImageIndex.
Oracle for 1-2 (pre-register): for one fort, every tower's (health, disabled) equal on both copies within 2 s of each
host change for >= 3 changes, and after `sub_1B94670` on the guest its manager leaves the world within 10 s; control:
Forts=0 -> guest towers unchanged.

## Negatives (METHOD / COVERED / NAMES)
- N1 AC4BFMP.exe has no fort code. METHOD: string regex `Fort|[Cc]aptur|NavalTower` (47 hits: MP capture-the-flag/
  territory, "Fortezza", no fort class names); `find_bytes` of class ids GcLNavalFort 0xDFC871B8, FortTowerManager
  0x4E1E2FFE, GcLNavalTowerACGA 0xD80CD5DD and AAE_NavalFortCaptured 0xD6E653D6 as LE dwords: 0 hits each. COVERED: the
  whole MP image bytes; strings cache 80,077. NAMES: none used. NEGATIVE.
- N2 No exe setter captures an open-world fort / writes its save state. METHOD: xrefs of every fort writer found
  (`sub_1B9B3E0`, `sub_1B94670` -> 1 caller each, the data action); save-root reflection (F5, 19/19 + 22/22 + 9/9 + 8/8 +
  8/8 + 4/4 fields); AAE 530 `push 212h` sweep -> 4 hits, 1 real (`sub_18A3300`, GcLNavalFort only), 3 unrelated (openssl
  line number 0x00EE9942, `sub_858AB0`, `sub_1CF5C00`). COVERED: those xrefs, those layouts, push-imm32 encoding. NOT
  covered: `mov reg,212h` encodings, data-built posts (AIActionDurangoEvent / accomplishment actions), non-reflected save
  members. Verdict: NEGATIVE for a fort-typed save field; UNPROVEN for "no other native capture poster".
- N3 `CaptureAllFortsDurangoEvent` is not a capture routine. METHOD: its class-info 0x0296E888 (class id 0xF01F757A, base
  DurangoEvent 0x30FEDBC0, size 4) is referenced only by its getter slot 0x0296B7A4 (3 xrefs: getter `sub_1426190`, clone
  `sub_1431340`, registration `sub_1A66EA0`); its vtable 0x026C32B4 only by ctor 0x014312F0 / dtor `sub_1431310`
  (`find_bytes "?? 32 6C 02"`: 16 hits, all ctor/dtor pairs at 0x01431080-0x01431418). COVERED: whole SP image.
  NEGATIVE (an Xbox One stats event built by data).
- N4 GcLLocalOfficer is not the commander: reflection 13/13 fields (bribes, interact Dominos). NEGATIVE for that class only.
- N5 Tower health writers: 4 stores + 1 lea in 0x017C0000-0x01810000 (mov/movss/fstp/lea `[reg+16Ch]`). NOT covered:
  outside that range, `add/sub`/memcpy forms. UNPROVEN as "only writers".
- N6 Save-load restore path for a captured fort: not found. METHOD: the reflected save containers (F5) and the
  serializer of MapIconSaveDataWorldItem `sub_133B0F0` (a reflection serializer, not an apply). NOT covered: the map icon
  manager's apply-on-load, mission history restore, inventory restore code. UNPROVEN.

## UNVERIFIED
- Which save container records "fort X captured" (mission step, inventory flag, map-icon item or data layer).
- That a guest's data reacts to kind-4 / `sub_1B94670` deaths exactly as to shot-down towers (manager leaves the world).
- That entity ObjectIDs of fort managers/towers match across copies.
- Which forts (if any) use GcLNavalFort; whether the map icon settings handle changes on capture.
- Guard respawn rules and spawn-key identity for fort garrisons.

## Next
1. Static: find the MapIconManager/World map icon apply-on-load (consumer of MapIconSaveDataItem.KeyObjectID) and the
   mission history restore; then one differential: dump AssassinSaveGameData sections of the owner's save before/after
   the play74 capture (two save files, no game run) - the section that changes names the container.
2. Build the host tower snapshot + guest `sub_1B94670` behind a flag (recipe 1-2) with the oracle above.
3. Re-apply FortCapture on every hostile sighting (not once per session) if the owner keeps shared captures; else leave
   it off under OwnSaves.

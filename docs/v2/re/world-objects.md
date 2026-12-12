# Dynamic world objects (not ships, guards, forts): what can duplicate or desync (2026-12-10)

Static only. IDA 9.3, `D:\AC4-RE\ida\AC4BFSP.exe.i64` (AC4BFSP.exe 1.08, base 0x400000, session 61ba513f) and
`D:\AC4-RE\ida\AC4BFMP.exe.i64` (session 09149f18). Every VA is SP unless marked MP. Nothing written to either idb.
Class rows from `ops/evidence/class-info-map.tsv` (via `known.py` and grep of the same file). Hash dictionary: no hashes were
resolved here (none needed). Other agents own: spec loading, ship crews, entity lifecycle, forts, ship visuals, NPC
spawning, ship population, MP replication. Their subjects are only pointed to here.

## Question
For floating loot / survivors / wrecks, explosives and breakables, animals, interactables, corpses, naval collectables,
treasure, and random land/sea events: where is each made, what is its state, is it the same on two copies from save +
position, what engine call sets it on the other copy, and is it synced by the mod today. Then rank what will visibly
duplicate or desync, and give recipes for the top items.

## Findings

### F1. The engine's global RNG has a time seed, so every roll differs between the two copies
- Global LCG object `*0x04DD992C`, state dword at +4: `seed = 1664525*seed + 1013904223`, roll `(seed>>8)*2^-24`.
  Wrappers: `sub_412340(a,b)` (int range, 97 code xrefs) and `sub_412380(a,b)` (float range, 160 code xrefs). Many callers
  also inline the step (e.g. 0x1205B63). There are 718 data xrefs to the pointer.
- Seeded once in `sub_A36900`: it allocates the object, then sets state = `sub_826630()` = raw `QueryPerformanceCounter`
  (0xA36900 body). If that is 0 it uses `sub_8266C0()` = QPC in ms. The pointer is stored only at 0xA36938 / 0xA36940 (see N1).
- So two copies on one save draw different numbers, and their draw order differs as well, because AI, FX and every
  caller share the stream. **Syncing the seed alone cannot make them agree.** Any rolled outcome has to be relayed as an
  outcome. Whether a load or checkpoint re-seeds the state: UNPROVEN (N1).

### F2. Sink drops (floating supply, "survivors") are rolled independently on each copy
- The ship's drop-state enters (from `design/shared-rewards.md` 1b, re-read here):
  - `sub_1205B30` (supply) and `sub_1205E20` (survivors). Both are thiscall with this = state; the GcLShip is at state+0xC.
  - Gate: the local ship must be present, and the attacker must be none or the local ship.
  - Then one inline LCG roll (0x1205B63..0x1205B9F) against GcLShip+0xFC (supply probability) or +0x120 (survivor probability).
- The pass paths are `sub_1205A70` (supply) and `sub_1205D60` (survivors).
  - They read only `state+0xC`.
  - They skip if the ship's boarded state is active: desc `off_28EA4C0` -> 0x028EA470, idx 49, the bit test on ship+0x40.
  - Offset: (0, 0, +0.5 x ship+0x504) for supply and (0, 0, -0.5 x ship+0x504) for survivors (the xor sign at 0x1205D60).
  - Then the SSrvNavalSupplyDrop service on the ship entity's component handle (`sub_6F5F70(ship+0xA4)`):
    `sub_19AF4D0(&offset)`, then `sub_19AF5F0(type)` (type = ship+0xF8 SupplyDropType or +0x118 SurvivorsDropType), then
    `sub_19AF560` (TryDropNavalSupply: `sub_A00CB0(ctx, comp, *0x04E259E0)` handler dispatch).
- "Survivors" are the same supply-drop service with a different drop type, not an NPC spawn path. They pay through
  ActionSavePirates (vt 0x0271E790, slot 22 `sub_1B49500` read at 0x0271E7E8): crew below the cap, else reales.
  - Whether their drop entity shows swimming humans: UNVERIFIED.
  - Sinking crew jumping overboard: not on this path (ship-crews agent).
- SharedRewards makes both copies pass the gate (`design/shared-rewards.md` s2). Each copy then rolls with its own
  QPC-seeded LCG (F1). So for drop probability p, a sink drops on exactly one copy with probability 2p(1-p) (0.5 at
  p=0.5), and when both drop, each copy has its own object.
- The service handler body (what entity is spawned) was not found: UNPROVEN (N6).
  - Handler table: `unk_4E38C8C`, built by `sub_1B26B00`; ids 0x04E259DC / E0 / E4; vtable 0x0271EE70; ctor at 0x1B48FC0.

### F3. Taking a supply drop is never relayed today
- GcLCollectableNavalSupplyDrop: vt 0x026F76E0, size 0x130, class desc 0x02A02488.
  - Ctor at 0x17EF990 (no idb function boundary; read as disasm).
  - +0xCC is a handle field set to the empty cell 0x04DD5F8C (0x17EFA4A). That matches the entity-handle pattern of chest
    +0xC0 / spawned +0xE8. That +0xCC is the drop's entity: UNVERIFIED.
- The mod's census already classifies it (`v2/engine/collect.cpp:21,107,147`, kind `kSupply`). But `EntityOf` knows no
  entity field for supply (`v2/engine/collect.h:77-78`), so `Send` logs "take with no entity position ... (not sent)"
  (`v2/sync/collect.cpp` `Send`).
- Result: a drop collected on one copy stays on the other. If both copies dropped (F2), both players can collect, which
  pays twice.

### F4. Ship weapons other than broadsides: floating fire barrels / mines
- NavalMineComponent: vt 0x026F4640, 0x2C0. Data-built (deserialiser `sub_17AB8F0`, only caller `sub_17B3AE0`).
- Related strings: `DropNavalMineOperatorData` 0x02707420, `NavalMineDeploymentSettings` 0x026A7524,
  `NavalMineExplodedEventCondition` (vt 0x026B1CA8), `onRequestFireBarrel` / `...teUseFireBarrel` /
  `...tonateFireBarrel` (0x026D43D0 / 0x026D42E8 / 0x026D4288, string tails), "Fire Barrel" 0x0268FD9C,
  "Powder Keg" 0x02692288, mortars (`SSrvMortars` 0x026BD3E8, `ActionFireShipMortar`).
- PeerShipFire relays only the fire signal `sub_18FC890` (`design/phase5-naval.md` 5d).
  - Whether the stern weapon (fire barrels) goes through `sub_18FC890`: UNVERIFIED.
  - Whether a mine's ShipDamageEvent has the Jackdaw as DamageSourceEntity, which the Naval relay keys on: UNVERIFIED.
- If either is "no": the partner's fire barrels float and explode only on its copy, and a guest's mine hit on an AI hull
  is not applied by the host.

### F5. Explosions and breakables
- ActionExplosion (vt 0x026A9000, 0x44) runs `sub_12B13B0`: vt slot 22, by analogy with ActionSavePirates' slot 22.
  That slot holds an explosion body, but the slot index is not proven for this class.
  - The body reads source and params (error strings 0x026A8AAC..0x026A8B08).
  - It collects nearby actors (`sub_129BAF0`, its only caller).
  - It hurts each one through `sub_133F760(target, src, dmg, kind, ..., 27, 0, 0)` (0x12B17DA).
  - These are scripted / data explosions: each copy runs its own when its script runs.
- ExplosionEvent: vt 0x027129C8, built in `sub_1A04680` / `sub_1A0CFE0`; there is also an ExplosionEventSeed.
- Other classes:
  - OLTrapObjectExplosion (string 0x0271FB8C).
  - BreakableComponent: vt 0x027001C8, 0x1A0, ctor `sub_18AF020`; events BreakableBreakEvent / BreakableShakeEvent.
  - DestructionComponent: vt 0x01E6F208, ctor `sub_7BFF80`.
  - ActionDestructionDestroyFragments: vt 0x026FEC20.
- A barrel or keg shot on one copy breaks and explodes only there. The deaths it causes reach the other copy only
  through guard ownership (kills sync). The barrel stays intact on the partner's copy and can explode a second time
  there. The keg's break path was not traced: UNVERIFIED.

### F6. Animals
- Classes:
  - AnimalActor: vt 0x0272CAF0, 0x410, builder `sub_1C79050`.
  - AnimalAI: 0x026DC598.
  - HuntingManager: vt 0x026AF530, 0x1B8, ctor `sub_12F8AD0`.
  - HuntingRegion: desc 0x02A38308.
  - AnimalSpawnedEvent (desc 0x02A38248) / AnimalUnspawnedEvent (vt 0x026D2FE8).
  - SharkComponent: vt 0x026C8190, ctor `sub_1485870`.
  - SharkSpawningInfo: desc 0x02A71700; a save struct of 10 entries, serialiser `sub_1A27360`.
  - Harpooning: HarpooningZoneManager 0x026EBC18, NavalHarpoonEvent 0x026F38D0, HarpoonSettings 0x026A2EC0.
  - Crowd fauna: BulkAIBird 0x01E66020, BulkFishWorldComponent 0x01E47170.
- Animal code in the AnimalActor band draws the global LCG (`sub_1C83990`: 0x1C83AEB). Its role is UNVERIFIED.
- The spawn function was not found: UNPROVEN (N7).
- Harpooning is a per-copy activity (zone manager plus the player's harpoon state). The partner's copy has no
  corresponding animal or event.
- Not synced by the mod: `grep -i animal|harpoon|shark v2/` hits only scimitar headers.

### F7. Corpses and dropped bodies
- CorpseUnspawnRequestEvent: vt 0x0271BCD0, desc 0x02A80790, pool registration `sub_1029060`. Its posters were not traced.
- GcLSrvAIReleaseDeadBodyCompletedEvent: vt 0x01E5D828.
- Body actions: CLLootDeadBody 0x026D9968, CLSearchDeadBody 0x026FCDD0, PickableBodyData 0x0272C488.
- The mod keeps a replica corpse as life 3 and stops driving it (`v2/sync/guards.cpp:201, 416-449`). The despawn rule is
  each copy's own (entity-lifecycle agent).

### F8. Interactables are world data on both copies; their state is per copy
- Classes:
  - HayStackComponent: 0x026EB238.
  - OLLadder: 0x0269F350.
  - SwingRopeComponent: 0x0270B3B0; also GameplaySwingRopeSimulation 0x027006F8.
  - OLCranksAndPullersDoor: 0x026848D0.
  - GcLElevator: 0x0270DEF8, 0xB10.
  - UnderwaterDivingBellComponent: 0x02712728; DivingBellActivationZoneComponent 0x0271EA40.
  - UnderwaterAirBarrelComponent: 0x026F3FE8.
  - GcLMayanPuzzle: 0x0268C930, 0x1140; lever and wheel events 0x026BF050 / 0x026BF078.
  - GcLObjectCarrier: 0x026B2300.
- They are placed by world data, so they exist the same on both copies. Their state (in use, opened, puzzle progress)
  is per copy.
- No crane or rope-launcher class name exists in the class map (name absence only, rule 5).

### F9. Collectables beyond chests, pages and fragments
- GcLTreasure (buried treasure, vt 0x02700910, 0x150, ctor `sub_18CFDF0`) and GcLCollectableDomino (0x026F0AF0) are
  outside or unsupported in the census: `ConcreteVt` has no GcLTreasure; domino has no entity field.
- The chest money roll `sub_FF1800` draws the LCG (0xFF18A7, 0xFF192E): per-copy amounts, as STATUS already says.
- No "Bottle" or "Stele" class name exists: only the UI string "Mayan Steles" (0x026C0D28). Which logic class carries
  bottles and steles: UNVERIFIED (probably GcLCollectableSpawned / Page, not checked).
- Shipwreck diving loot: chest-kind objects are covered by SharedCollect only when they are GcLCollectableChest
  (UNVERIFIED per wreck).

### F10. Random sea and land events
- Weather is synced (`WorldWeather`). Storm-tied objects:
  - WaterSpoutComponent: vt 0x026BBD38, 0x1D0, ctor `sub_13BA690`.
  - WaterSpoutCondition 0x026A4660, ActionWaterSpout 0x02709E68, ActionNavalStorm 0x027123F0.
  - ActionRogueWave (vt 0x02692178) is embedded in **NavalManager** (vt 0x02692740) at +0x230: ctor `sub_10A4180`
    stores the vtable at 0x10A434A. NavalManager is a per-World object on each copy.
- Where waves and spouts are placed, and whether that is deterministic: UNVERIFIED. The launch path was not traced; the
  slot-22 guess gave `sub_1086D50` (NavalManager update `sub_10A12F0`), which reads settings `*(0x04DE6D48)+0x848`
  (+0x3F4, +0x39C, +0x3A0) and is not proven to be the wave.
- Naval scenarios: GclNavalWorldScenario (vt 0x026D4070, ctor `sub_155B4D0`), NavalWorldScenarioRole / Position, and
  NavalConvoyManager 0x0268CDD8. These spawn ships, so they belong to the ship-population agent.
- Land events:
  - SystemicManager: vt 0x026DE768, dtor `sub_1658EE0`.
  - GcLGuardAmbush: vt 0x026E0FA8, 0x178, ctor `sub_167FBD0`; strings "AmbushWave", "Ambush Triggered".
  - **GcLPirateHostage** (pirates to rescue, from the name, 0x026B5E58, 0x390, ctor `sub_1377900`): vt slot 70
    (0x026B5F70) = `sub_1381EF0` -> `sub_1378F70` (0x1A57 bytes), which draws the global LCG 4 times (0x137925F,
    0x13792B1, 0x13792F2, 0x137A3C3). Each copy runs its own hostage event; the rescue's crew reward goes only to the
    rescuing copy.
  - HiredSync covers courtesans and mercenaries only (`v2/core/config.cpp:116`), not hostages.
- Carriages / convoys on land: SP has no `Wagon*` or `Carriage` strings; MP has 13 (WagonAmbushEvent etc., N4). In SP
  that is a name absence only.

## Table
| class (vt) | spawn / create | state | same on 2 copies? | set-state call on the other copy | mod |
|---|---|---|---|---|---|
| sink supply drop (service 0x0271EE70; logic GcLCollectableNavalSupplyDrop 0x026F76E0) | `sub_1205B30` roll -> `sub_1205A70` -> `sub_19AF560` | exists / taken | **no** (QPC LCG roll per copy, F1-F2) | `sub_1205A70(ecx=state{+0xC=GcLShip})` (forces the drop); take: SharedCollect chain via `sub_A014A0` | both roll (SharedRewards); take not relayed (F3) |
| sink "survivors" drop (same service, type +0x118) | `sub_1205E20` -> `sub_1205D60` | exists / taken -> ActionSavePirates `sub_1B49500` | no | `sub_1205D60(ecx=state)` | as above |
| floating fire barrel / mine (NavalMineComponent 0x026F4640) | data template (`sub_17AB8F0`); deploy op `DropNavalMineOperatorData` | floating / exploded | no (made by the player's input on one copy) | not found (UNVERIFIED: does `sub_18FC890` cover the stern) | UNVERIFIED (PeerShipFire = broadside signal) |
| wreck / sinking hull | GcLShip states 94 -> 93 (`design/phase5-naval.md`) | sinking / sunk | yes when the hull is synced | hull setter (Naval) | synced via Naval (other agent) |
| scripted explosion (ActionExplosion 0x026A9000) | `sub_12B13B0` (slot 22) | one-shot damage `sub_133F760(...,27)` | yes if both scripts run | none needed (the script runs on both); the damage goes through guard ownership | not synced |
| explosive barrel / keg / breakable (BreakableComponent 0x027001C8, DestructionComponent 0x01E6F208) | world data | intact / broken | no after a hit | UNVERIFIED (break event BreakableBreakEvent) | not synced |
| land animal / shark / whale (AnimalActor 0x0272CAF0, SharkComponent 0x026C8190) | UNPROVEN (N7) | alive / pose / dead / looted | no (LCG in AI; spawn rule unknown) | none known | not synced |
| harpooning (HarpooningZoneManager 0x026EBC18) | activity | per player | no | none | not synced |
| birds / fish (BulkAI*) | bulk system | cosmetic | no | none | ignore |
| doors, haystacks, ladders, ropes, elevators, diving bells, Mayan puzzle | world data | in use / opened / progress | object yes, state no | none known (statechart triggers, UNVERIFIED) | not synced |
| corpse / dropped body (CorpseUnspawnRequestEvent 0x0271BCD0) | NPC death | lying / looted / unspawned | no (per-copy death pose and despawn) | guard ownership (life 3) | partly (guards) |
| chest / shanty page / animus fragment | world data | taken | yes (position identity) | `sub_A014A0` trigger chain | **synced** (SharedCollect) |
| supply drop take, domino, GcLTreasure (0x02700910) | world / drop | taken / dug | treasure, domino: yes; drop: no | same chain once an entity field is known | not synced |
| rogue wave (ActionRogueWave in NavalManager +0x230), waterspout (0x026BBD38) | NavalManager / storm | active / position | UNVERIFIED | none known | weather only |
| pirate hostage (GcLPirateHostage 0x026B5E58), ambush (0x026E0FA8), systemic (0x026DE768) | systemic | running / freed / failed | no (LCG in `sub_1378F70`) | UNVERIFIED (statechart triggers) | not synced (guards claim the NPCs) |

## Ranked desync list (most visible first)
1. **Sink drops** (F2, F3): on every sink with drops, one copy has a drop the other lacks (probability 2p(1-p)), or both
   have their own and both players collect, so the reward lands twice.
2. **Animals** (F6): jungle predators, sharks while diving, whales or sharks while harpooning. Each copy has its own set,
   so a partner fights an animal you cannot see, and looted carcasses differ.
3. **Explosive barrels, kegs and breakables** (F5): broken on one copy, intact on the other, and able to explode twice.
4. **The partner's stern weapons** (F4): fire barrels and mines may exist only on the shooter's copy. UNVERIFIED until
   the stern-fire path is read.
5. **Land random events** (F10): pirate-hostage rescues and ambushes run independently. Rescue crew and rewards land
   only on one copy, and the event can be done twice.
6. **Buried treasure and dominoes** (F9): dug or taken on one copy, still there on the other, so the reward repeats.
7. **Rogue waves and waterspouts** (F10): weather is shared, but the wave and spout instances are probably per copy
   (UNVERIFIED).
8. **Corpses and dropped weapons** (F7): positions and despawn timing differ; low impact.
9. **Interactable state** (F8): doors, haystacks and puzzles; low impact outside missions.
10. Birds and fish: cosmetic.

## Recipes

### R1 Sink drops: host decides, both copies drop the same
1. Guest, for a bound hull (the netId map in sync/ships): detour `sub_1205B30` / `sub_1205E20` and return without
   rolling.
   - Both are thiscall, no stack args; the original is not called.
2. Host: detour the pass paths `sub_1205A70` / `sub_1205D60` and send `kDrop {netId, kind 0 supply | 1 survivors}`.
   - Both are usercall with ecx = state; only state+0xC is read.
   - Widen the host's gate to "either player engaged within `SharedRewardsWindowSec`": reuse the SharedRewards
     attacker-cell swap so a guest-only sink (attacker = the guest's ghost) still rolls on the host.
3. Guest on `kDrop`: build a 16-byte block with +0xC = its bound GcLShip and call `sub_1205A70` / `sub_1205D60` with
   ecx = that block, on the game tick.
   - The ship's own +0x504 / +0xF8 / +0x118 and boarded bit then apply, and the drop lands at the same ship-relative
     offset.
4. Oracle S-drops (pre-register):
   - Pass: for every host sink, the count of new kSupply census objects within 60 m of the sink point within 10 s is
     equal on both copies, and pairwise drop distance is <= 3 m.
   - Control (module off): at least 1 mismatch in 10 sinks is expected for p in (0.2, 0.8).
   - Negative check: no drop on the guest without a `kDrop`.

### R2 Supply take: no double collect
1. Confirm the entity field: run the existing `EntityScan` (`collect.h:79`) on a live kSupply concrete and expect +0xCC.
   Then add it to `EntityOf` / `OwnerPos`.
2. Identity: drops float, so use the drop's **home** (first census position, as for pages) plus `kDrop`'s netId. Match
   by netId + kind when present, else by home within 1.0 m.
3. The rest of SharedCollect stays as it is: chain relay, `sub_A014A0`, echo ring.
   - The receiver's engine pays its own player through the drop's own path, so each player gets its own reward once.
   - "Both get it" here means one take and two rewards, by design (the same rule as chests).
   - If the owner wants one reward only, skip the chain on the receiver and post only Collected/Lost to remove the
     object. That needs the drop chart's triggers: UNVERIFIED.
4. Oracle: one sail-through take on the host gives the guest's drop gone within 1 s, 0 echoes, and both inventories +1
   take each (or +0 on the receiver in the one-reward variant).

### R3 Stern weapons
Static first: read `sub_1962290` and the `onRequestFireBarrel` handler.
- If the stern goes through `sub_18FC890(side, ...)`, PeerShipFire already relays it: verify with S-shipfire using the
  rear weapon.
- If not, relay the stern order the same way (the side / weapon id) and replay it on the ghost with `sub_11D4A50`.
- Check that a mine's ShipDamageEvent +0x68 is the Jackdaw, so the Naval relay forwards guest mine hits.

### R4 Generic "statechart trigger relay" for placed GcL logic (treasure, domino, hostage, ambush, Mayan puzzle, elevator)
SharedCollect's `sub_A00FD0` detour already sees every trigger on every GcL statechart owner. Extend it per class:
1. vtable -> kind: GcLTreasure 0x02700910, GcLCollectableDomino 0x026F0AF0, GcLPirateHostage 0x026B5E58,
   GcLGuardAmbush 0x026E0FA8, GcLMayanPuzzle 0x0268C930, GcLElevator 0x0270DEF8.
2. Entity field: find each by `EntityScan`.
3. The completion trigger, read from each class's statechart builder (as `sub_1C584F0` was for the chest).
4. Relay the chain, keyed by position.
Each class is UNVERIFIED for the runtime at +0x20 and for its builder. Do treasure first: it is collect-like and has a
reward.

### R5 Animals
Static first:
1. Find the poster of AnimalSpawnedEvent (desc 0x02A38248 -> 0x02A36040 -> `sub_1924BA0`), and HuntingManager's update.
2. If animals spawn from region data near a player, the host-authoritative route is the guard route: ownership +
   replica bodies (Guards=2 infrastructure) with AnimalActor bodies.
3. The cheap interim: hostile animals that attack the partner's puppet are invisible to the partner, so suppress damage
   from non-owned animals. UNVERIFIED.

### R6 Breakables / kegs
Static first: trace BreakableBreakEvent's poster (string 0x027093B4) and the keg's ignite. Then relay `{pos, kind}` and
post the same event on the nearest BreakableComponent owner within 0.5 m on the other copy.

## Negatives (METHOD / COVERED / NAMES)
- **N1 Who stores the RNG pointer.** NEGATIVE: no other code stores the pointer.
  - METHOD: `insn_query mnem=mov op0=0x04DD992C` over .text 0x401000-0x1E3A000 in five windows; the last window ended
    untruncated.
  - COVERED: mov-to-absolute stores. NAMES: `sub_A36900` (0xA36938, 0xA36940) only.
  - SKIPPED: xchg / cmpxchg / stos families, and stores to the state word through a register (`[reg+4]`; 718 data refs
    not enumerated). So "the state is never re-seeded (load / checkpoint)" is **UNPROVEN**.
- **N2 Callers of the supply-drop service.** NEGATIVE for SP: only the two sink drops reach TryDropNavalSupply.
  - METHOD: code xrefs to `sub_19AF560` / `sub_19AF5F0`, and data xrefs to service id 0x04E259E0.
  - COVERED: direct calls (2 + 2, all in `sub_1205A70` / `sub_1205D60`); the id's 3 data refs (`sub_19AAA30` init,
    `sub_19AF560`, `sub_1B26B00`).
- **N3 MP (AC4BFMP.exe).** NEGATIVE for MP names only.
  - METHOD: `find_regex` over the MP string cache (80,077 strings),
    `NavalSupply|HuntingManager|SystemicManager|NavalMine|WaterSpout|RogueWave|AnimalActor|Harpoon|GcLCollectable|Wagon[A-Z]|SharkComponent`.
  - COVERED: 0 hits except Wagon* (13: WagonAmbushEvent, WagonDamageEvent, ...; positive control).
  - MP does have CorpseUnspawnRequestEvent (0x0138FB5C), BreakableComponent (0x013A5278), HayStackComponent
    (0x013A524C) and many `*EventSeed` classes, its replicated events (MP-replication agent).
  - No MP code was followed.
- **N4 Carriages in SP.** Name absence only.
  - METHOD: `find_regex` `Wagon|Carriage|Cart[A-Z]|Horse` over 110,374 SP strings.
  - NAMES: only Horse animal strings and "CartHorse" (0x026C068C). This says nothing about the system (rule 5).
- **N5 Bottle / stele classes.** Name absence only.
  - METHOD: `find_regex` `Stele|Bottle|...` over SP strings.
  - NAMES: only "Mayan Steles" 0x026C0D28 (UI string).
- **N6 SSrvNavalSupplyDrop's handler body.** UNPROVEN.
  - Followed: the vt 0x0271EE70 slots, the table builder `sub_1B26B00`, and descriptor neighbours 0x02A82610 ..
    0x02A82630. `sub_1B439C0` (no idb function, read as disasm) and `sub_1B43C90` turned out to be a movement /
    targeting component (trigger `*0x04E38364`, built by `sub_1B26C80`), not the drop.
- **N7 Who spawns animals.** UNPROVEN.
  - Followed: class-desc chains for AnimalSpawnedEvent and SharkSpawningInfo (that one reached a save serialiser,
    `sub_1A27360`).

## UNVERIFIED
- GcLCollectableNavalSupplyDrop +0xCC is its entity handle.
- What the survivor drop looks like (human swimmers or not).
- Whether the stern weapon (fire barrels) goes through `sub_18FC890`, and the damage source of mines.
- ActionExplosion's execute is vt slot 22: inferred from ActionSavePirates.
- The ActionRogueWave launch path and determinism; NavalManager's `sub_1086D50` is not proven to be the wave.
- That GcLPirateHostage is the "pirates to rescue" event (from the name), and what its LCG draws decide.
- `sub_1C83990` is animal AI (from its address band).
- Re-seeding of the LCG after boot (N1).
- That the placed GcL classes in R4 have a statechart runtime at +0x20 that goes through `sub_A00FD0`.

## Next
1. R1 + R2: the highest yield, and everything needed is mapped except the +0xCC check.
   - Live probe: `EntityScan` on one kSupply.
   - Read the drop's statechart builder for its Collected trigger.
2. Read `sub_1962290` and the fire-barrel request handler to settle F4 statically.
3. Find GcLTreasure's statechart builder and dig trigger, then do R4 for treasure.
4. Trace the AnimalSpawnedEvent poster and HuntingManager's update: decides R5.
5. Trace the BreakableBreakEvent poster and the keg ignite: decides R6.
6. Differential: read `*(*0x04DD992C+4)` on both copies before and after a save load. That settles N1, which is a
   runtime-only fact.

## Addendum 2026-12-11: the supply drop's +0xCC is TargetFX, not its entity (static, SP)
- `GcLCollectableNavalSupplyDrop` serializer = vtable slot 2 `sub_17D38C0` (base part `sub_FCEAE0`). Its reflected fields,
  each as `sub_9FBBE0` / `sub_9FC0B0(type, this+off, desc)` with the descriptor's name hash at desc+4 and type at desc+8
  (names by the AC4Tweaker dictionary via `ops/tools/known.py`):
  | off | descriptor | name | type |
  |---|---|---|---|
  | +0xCC | 0x029FE140 | 0x68E4946B **TargetFX** | 0x824A23BA FX |
  | +0xD8 | 0x029FE100 | 0x29645C3D OpenChestMessage | 0x81A7045D UIString |
  | +0xE0 | 0x029FE1A0 | 0xD1103A94 SFX_Play_NearTarget | 0x7E42F87F SoundInstance |
  | +0xF8 | 0x029FE1C0 | 0xF2C94496 SFX_Stop_NearTarget | SoundInstance |
  | +0x110 | 0x029FE1E0 | 0x54C36EA6 SFX_Play_OnCollection | SoundInstance |
  plus raw reads into +0xC0, +0x128 (byte), +0xC4, +0x90..+0x9C, +0xC8, +0xA0..+0xBC.
- So F3's "+0xCC = the drop's entity (UNVERIFIED)" is **REFUTED**: +0xCC is an FX handle; the empty cell 0x04DD5F8C is just
  the empty handle. No field of the class serializer has the Entity type (0x0984415E). METHOD: decompile of slot 2 and
  the five descriptors' bytes. COVERED: this class's own serializer. NOT covered: the base serializer `sub_FCEAE0`.
- `NavalSupplyDropEntity` (crc32 0x1F38F09D, type Entity) exists only as a field of a large settings object, +0xA44 in
  serializer `sub_1930ED0` (0x01931E4F, descriptor 0x02A39FE8): the drop's entity *template*, not a per-drop link.
- Consequence for R2: identity cannot come from an entity field. Route kept for design: pair a take by the drop's
  source (SinkDrops' kSinkDrop ship NetId + kind, the first new kSupply logic object after that copy's drop call), not by
  position. UNVERIFIED that the logic object is created inside or right after `sub_19AF560` on the same tick (the
  service handler body is still unfound, N6).

## Addendum 2026-12-11 (2): R3 stern weapons - what the fire event carries (static, SP)
- The player's naval fire `sub_1962290` (a4 = the ship's GcLShip) builds a fire event (`sub_10828B0`, posted by
  `sub_649FE0` at 0x01962500) with +0x44 side = GcLShip vt+0x8C (`0x0121F0E0`: `mov eax,[ecx+0C8h]`), +0x48 = 1, +0x8C =
  GcLShip vt+0x7C (`0x0121F130`: `mov eax,[ecx+0F4h]`), and then calls the fire signal `sub_18FC890(.., side, 5, 2, 0, 1, ..)`
  (0x0196252A) **only when vt+0x7C != 8** (0x01962511).
- The scripted order `sub_11D4A50(gcl, side, force)` (PeerShipFire's replay) builds the same event: +0x44 = side, +0x48 =
  2, +0x8C = the ordered ship's own vt+0x7C (0x011D4B08), +0xC3 = force.
- GcLShip+0xF4 writers in 0x01200000..0x01240000 (store sweep, mov/add/sub/inc/dec/or/and/xchg with disp 0xF4): the
  serializer `sub_1208D00` (0x01209019, a raw read: authored data), the ctor `sub_1224300` (0x012243DC, 0) and the
  activation `sub_12040B0` (vtable slot 8, 0x0120411E, 0). Other hits in that range belong to other classes (ctors
  `sub_121E260`, `sub_121E3E0`, `sub_121C4D0`, `sub_12033E0`). So +0xF4 is a per-ship authored value, **not** a
  current-weapon selection; the 8 that skips the signal is a ship kind, not a weapon. NOT covered: stores outside that
  range, `lea` + displacement-free stores (rule 3) - UNPROVEN as "only writers".
- Consequence: the fire path above is the broadside path; the weapon is not chosen through +0xF4. Stern weapons (fire
  barrels, mines) were not found on this path; R3 stays open (next: `onRequestFireBarrel`'s handler, string xref).
- Dead end (2026-12-11): the only xref of `onRequestFireBarrel` (0x026D43D0) is `sub_15741A0`, which registers it
  next to `onOddsInvalidated`, `onRequestOpposition`, `onBattleLaunched`, `onPause/Resume/FleePlunderBattle`. That is
  the fleet battle mini-game's UI script (handler `sub_15379A0` -> slot pick `sub_10A8D60(3)` -> `sub_156AD50`, event
  0x026D42E0), not the Jackdaw's stern weapon. Next leads for R3: `NavalMineComponent` (0x026F1B88), `MineDropPatterns`
  (0x026B3520), `DropNavalMineOperatorData` (0x02707420); `SSrvMines` (0x026D7CEC) has no xref (rule 2: not yet a negative).
- R3 mines (2026-12-12, static SP): NavalMineComponent (vt 0x026F4640, size 0x2C0) is built only by its class factory
  `sub_17B3AE0` (vt slot 0) -> ctor `sub_17AB8F0`: a mine is an entity carrying this component, built from data. Slot 31
  `sub_17C8CA0` is its update: three timers (+0x228/+0x230 armed by +0x238 -> `sub_17C73D0`, the detonation: 446 lines,
  posts an event via `sub_649FE0`; +0x248 by +0x258 -> `sub_178EFF0`, which deactivates two sibling components and the
  entity, `sub_714080(.., 0)`; +0x268 by +0x278 -> flags a sibling +0x91). Slot 7 `sub_17975F0` releases handles (dtor
  side). The drop path (who builds the mine entity behind the Jackdaw) is NOT found yet; `MineDropPatterns` and
  `DropNavalMineOperatorData` strings have no xrefs (data-driven names, rule 2: not a negative). Design lead: relay the
  drop (pose + time) and build the partner's mine from the same template on the receiving copy, or relay the detonation's
  damage only (PvpShips-style). UNVERIFIED which the mine's damage path needs.

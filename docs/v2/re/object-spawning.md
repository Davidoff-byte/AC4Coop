# Object spawning: every runtime object, not just NPCs

Companion to `spawner-system.md` (NPCs) and `entity-component-tick.md`. Binary: `AC4BFSP.exe` 1.08,
imagebase 0x400000, IDA copy `D:\AC4-SPAWN\ida\AC4BFSP.exe.i64`. MP cross-check: `AC4BFMP.exe` (§8).
Tags: **[static]** decompile/bytes only, **[gate]** offline signature check passed, **[live]** seen in game,
**[unverified]** hypothesis to test.

## 1. Model

There is one generic path for every runtime object. NPCs, props, ropes, smoke, crates, FX and naval
objects all go through it. What differs per type is *who holds the template* and *who removes it*.

```
template (Entity in a loaded data file)
  -> Instantiate  sub_527BA0   thiscall(src, Entity** out)            [static][gate]
        Begin sub_A2D5A0(0,1); src->vt[3] Duplicate(0,0); End sub_A2F320
        out->+0x50 |= 4 | 8 | 0x800000   (bit 2 = runtime instance, swept on world unload)
  -> SetPosition  sub_431490   thiscall(ent, __m128* pos16)           [static][gate]
        writes matrix translation +0x40 (keeps w), Hierarchy ent+8 -> sub_6BC3A0, then sub_637B40(ent+0x10)
  -> World::AddEntity sub_70E860 thiscall(world, ent)                [static][gate]
        = sub_5A8A80(world, ent, 0xFFFF, 0) ; cdecl(world, ent, u16 cb (0xFFFF -> ent+0xA8), flag)
        -> sub_5A7F20 queued add (applied by the world pump, not immediately)
  -> World::RemoveEntity sub_70E880 thiscall(world, ent) -> sub_5A8AC0 -> sub_5A8080 (ecx = dword_2AC17A0)
```

Entity fields used: +0x08 Hierarchy, +0x10 world matrix (translation +0x40), +0x50 flags, +0x5C world,
+0x60 component array (u16 count +0x66), +0xA8 callback id, +0xC8 handle record, +0xD0 world-membership
count, +0xE8 AI. Components: `GetComponentByType sub_5200C0`. Class name of any reflected object:
vtable slot 5 is `A1 imm32 C3` (rec = *imm) or `B8 imm32 C3` (rec = imm); name pointer at rec+0xC
(verified on GamePlaySettings: vt 0x026956A8 slot5 0x10A9D80 -> 0x028BD5C4 -> 0x028C1378 -> +0xC "GamePlaySettings").

World entity list [static, live pending]: world+0x7C container; handle-record array at world+0x80, count
+0x84, cap|flags +0x88; record {obj, weak, flags|strong}, object = obj & (flags >> 31) (sub_562110 sweep,
sub_55D920 copy).

Tick: an added entity is ticked through its components (see `entity-component-tick.md`); nothing extra is
registered per object type on this path.

## 2. SDK entry points (`v2/engine/objsdk_sigs.h`, gate in `objsdk.cpp`)

| Name | VA | Signature | Hits |
|---|---|---|---|
| Instantiate | 0x00527BA0 | `55 8B EC 56 6A 01 6A 00 8B F1 E8 ? ? ? ? 8B 06` | 1 |
| SetPosition | 0x00431490 | `55 8B EC 56 8B F1 8B 4E ? 85 C9 74 ? E8 ? ? ? ? 0F 28 05` | 1 |
| WorldAdd | 0x0070E860 | `55 8B EC 8B 45 ? 6A 00 68 FF FF 00 00` | 1 |
| WorldRemove | 0x0070E880 | `55 8B EC 8B 45 ? 50 51 E8 ? ? ? ? 83 C4 08 5D C2 04 00` | 5 (VA-checked, not unique) |
| QueueAdd | 0x005A8A80 | `55 8B EC 8B 45 ? B9 FF FF 00 00 66 3B C1` | 1 |
| GetComponent | 0x005200C0 | `55 8B EC 56 8B F1 8B 4D ? 8D 45 ? 50 51 8B CE E8 ? ? ? ? 0F B7 56` | 1 |

Offline oracle: `py -3.14 tools/objsdk_sigs_check.py` -> VERDICT OK (2026-12-13). In-game the gate logs
`[ObjSDK] <name> -> ok/FAIL` and `[ObjSDK] gate PASS/FAIL`; every SDK call refuses (`kNotReady`) when
the gate failed.

API (`objsdk.h`): `Instantiate(templ)`, `SetPosition(ent,x,y,z)`, `AddToWorld(world,ent)`,
`RemoveFromWorld(ent)`, `Spawn(templ,world,x,y,z)`, `WorldOf`, `MemberCount`, `Position`, `ClassName`,
`Components`, `HasComponent`.

**How to spawn any object from an ASI:** find a live entity of the type (scan the world list, or a template
handle below), `Spawn(entity, world, x, y, z)`. Cloning a placed entity duplicates its components (vt[3]),
so a cloned rope keeps its rope/navigation components. Whether the clone's climb/nav data is live without
a streaming re-registration is the open question the F9 test answers (§9).

## 3. Who calls Instantiate (42 sites, SP) [static]

| Site | Holder / template | Notes |
|---|---|---|
| sub_48DE40 | FXSpawnedEntity (vt 0x01E458E8) slot 8 | pooled when this+104 bit 2 (list +108, u16 +114, free = +0xBC == -1), else instantiate this+96; slot 12 sub_490C20 adds when world+2176 == 1 |
| sub_1128740 | SpawnObjectParams (vt 0x026976F0) slot 31 | this+0x98 template set -> 527BA0, else generic sub_46D8E0. Spawn pipeline spawns plain objects too |
| sub_1598AF0 | SpawnInventoryParams (vt 0x026D5F88) slot 31 | sub_1591F40 check, 527BA0, clears byte +341 |
| sub_1462DB0 | GamePlaySettings+0x474 sub-struct +0x540 | smoke bomb |
| sub_1770970 | +0x544 | type 8, sets AI +0x64 = 177, adds via 5A8A80 to this+0x28 |
| sub_144DAB0 | +0x548 / +0x54C | chosen by body role bits +0x9C; caller sub_1823040 |
| sub_16BD5C0 | +0x554 | attached to bone 0x3FB2B4E5 |
| sub_143B730 | +0x564 | position only; callers 182F1B0, 1850B00, 1A7FD70 |
| sub_143B7B0 | +0x568 | attach to bone 0x2C52A0B0 |
| sub_19064C0 | +0x56C | hand attach bone 0xA9605A03 |
| sub_143B8C0 | +0x574 | callers 15ACD50, 1B823D0, 1CF2C10 |
| sub_143B900 | +0x578 | caller 19C2F50 |
| sub_143B5B0 | CheatManager slot (<- 16E9EC0) | |
| sub_106AC80 / sub_106ABF0 | naval manager sub_108A7F0 / sub_10914B0 | settings this+200: +2640 template, +2644 cap; list this+700 (u16 +706); evicts oldest |
| sub_11227A0 / sub_1122850 (<- sub_112EB50) | templates this+140 / this+184 into world this+200 | 64-byte record list a1+380 re-placing entities; water splash FX [unverified] |
| sub_1303330 | snare NPC clone | |
| sub_16D3930 / sub_16D3BD0 | NavalCrewPropData / NavalCrewMultiplePropData | crew props |
| sub_1889620 (<- 1A63F00) | switch kinds 0,1,2,6,13-15 templates +32/+40/+48/+72/+60 | |
| sub_7B4470 | dword_2AC385C+8 template | callers 14F9F00, 159A900, 181D8B0 |
| sub_1459DD0 | 10 sites, templates this+176/+180.. | caller 0x145B4B6 has no function boundary |
| others | 544E90, 11AF970, 15B3AD0, 15E3B10 (StatechartState, template world+2312->+28), 188B700, 1900B20, 1A904E0, 1AA7050, 1AA73E0, 1B818A0 | |

AddEntity sub_70E860: 37 callers. QueueAdd sub_5A8A80: 26 callers (incl. pipeline 422FF0 <- sub_5B1E90,
group adds 6D06A0 / 718300, GameplayCoordinatorWorldComponent 73C190, transient ring 76FEF0).

## 4. Per-type table

| Type | Create | Place | Stream in/out | Register | Destroy |
|---|---|---|---|---|---|
| Placed world props, ropes, beams, ladders, crates, haystacks | loaded with their data group (EntityGroup vt 0x01E4A128 / WorldEntityGroup vt 0x01E64680, ctor sub_6DEFC0) | from data | group slot 30 sub_4F8AF0 adds children (+0x140, u16 +0x146), slot 31 sub_4F8B50 removes; see §4a: world root added once on load, graphics registration streams | world start sub_7224F0 (world+0x30 groups via 6D06A0), sub_71D010 -> sub_718300 (world+0x44 root arrays, flag 1) | group remove / world unload |
| NPCs | spawn pipeline | see spawner-system.md | spawner-system.md | 5A8A80 | spawner-system.md |
| Spawned objects via spawn params | SpawnObjectParams / SpawnInventoryParams slot 31 | pipeline | pipeline | 422FF0 -> 5A8A80 | pipeline |
| Smoke, gear throwables | GamePlaySettings template + 1462DB0 etc. | SetPosition / bone attach | n/a | AddEntity | runtime flag sweep / owner |
| Dropped items (transient) | sub_42DCB0 from human states 1DE8230 / 1DE8470 | entity pos | n/a | ring sub_76FEF0 (5A8A80, cb ent+0xA8) | ring evicts oldest via RemoveEntity when over cap |
| FX entities | FXSpawnedEntity slot 8 (pool or instantiate) | owner | n/a | slot 12 AddEntity | pool return (+0xBC = -1) |
| Naval objects / wreck debris | sub_108A7F0 / sub_10914B0 | template a4 at a3 | n/a | add with flag 1 to this+8 world | evicts oldest runtime entity (components sub_1782840 / 1782890) |
| Ship projectiles | ShipProjectile vt 0x02692380 ctor sub_1092880 (0x2C0) + BallisticProjectile component vt 0x026983A8 ctor sub_1140170 | ballistic | n/a | not via 527BA0 [static, caller map incomplete] | dtor sub_113AFF0 |
| Rope / climb nav | SwingRopeComponent vt 0x0270B3B0 (0x140), RopeComponent 0x01E4CDD8, RopeComponentNew 0x01E57628, Beam/Climb/GroundCustomNavigationZone 0x02702348 / 0x026B39D0 / 0x02693600, OLLadder 0x0269F350 | data | with group | with entity | with entity |

Not mapped yet: animal spawn source, supply/loot chest handler, which call sites spawn land projectiles.
Streaming: see §4a. These are UNPROVEN gaps, not negatives.

## 4a. How placed objects come in (streaming) [static, 2026-12-13 pass 2]

All 26 direct callers of QueueAdd sub_5A8A80 and all 37 of AddEntity sub_70E860 were listed (xrefs_to,
SP). sub_5A7F20 (the queue) and sub_5A8080 (remove) each have exactly one caller (5A8A80 / 5A8AC0), so
every world add and remove in SP goes through those two entries. The only callers that add *placed data*
in bulk are:

- **World root, async:** sub_71D0F0 (called by world start sub_7224F0 and by the world command processor
  sub_924F60 case 3) starts an async resource load sub_A2A6C0 of the root at world+72 (ids at root+12/+16)
  with completion callback sub_71D0A0. The callback (only when world+2176 <= 1) queues sub_71D010, which
  swaps world+72 into world+68 and runs sub_718300: QueueAdd(world, e, 0xFFFF, **flag 1**) for every entity
  in the root's two arrays (+0x0C / u16 +0x12 and +0x14 / u16 +0x1A).
- **World groups at start:** sub_7224F0 -> sub_6D06A0 adds each entity of the world+0x30 group list.

The world command processor sub_924F60 (8 cases; enqueued by sub_9252E0, sub_925570, sub_925670) is the
time-sliced side: case 6 walks a group's entity array (+0x10, count +0x1C) from index a2 with budget a3 and
registers each entity with the graphics manager (sub_924E20 -> sub_8AE670, children via sub_5001A0); case 7
unregisters a whole group (sub_924E20 per entity, then sub_48D9A0(world, group, 0)); cases 0/1 do one entity,
gated on +0xD0 (world-membership count) and +0x58. sub_924C60 is the graphics removal (sub_8AF3E0).

Reading [static]: entities of a loaded area join the **world** once (root/group add); what streams by
distance afterwards is their **graphics registration**, not world membership. UNPROVEN until the live probe:
oracle = while travelling, `[ObjProbe] new ADD` lines whose return address is 0x718361/0x7183AD (root add)
appear only at load, and no other ADD return site fires per cell. If a different site fires in bulk while
moving, that site is the cell loader. Not yet decoded: what decides which group gets case 6 (sub_9252E0
family), and the RegionCellData classes' role.


**Live result 2026-12-14 (runs pid 24868 and 27520, SP 1.08, copy D:\AC4-SPAWN\game) -- corrects the reading above:**
the world-root sites 0x718361 / 0x7183AD never fired in either run (two world loads each: the Animus loading
room, 38 entities, then the Caribbean world, ~4,230 entities). Placed content near the player -- buildings
(EventListener + many Visual), ships (EntityGroup with WatercraftAttributes), barrels (ImpactSplash +
BarrelSound + Pickable), crew (LiteCrewNPCAIComponent) -- arrived through
`QueueAdd <- 0x00423007 (sub_422FF0) <- 0x005C581E (sub_5C5770) <- 0x005B1FD6 (sub_5B1FB0)` with cb 0x000B and
flag 1. sub_5C5770 is the spawn-request build job (client vt[22]) and sub_5B1E90 -> sub_422FF0 the completion
add, the same pipeline as NPCs (`spawner-system.md`, `npc-spawning.md`). After teleporting about 1 km out to sea
(chars 58 -> 1), new adds through the same site appeared for crew NPCs of nearby boats. So: **placed objects
stream in as spawn requests through the NPC spawner pipeline**; the requester that files them per area is the
next thing to decode (owner at req+12, vt[3] is the completion). Graphics registration (sub_924F60) is a
separate layer and was not probed.

Dead end recorded: sub_41F540 (<- sub_420790) instantiates by name from `[name]` markup in a UTF-16 string and
adds to world -- inline objects in text, not a streamer.

## 5. Notes for the rope dart thread

- Rope spawning is owned by the rope dart thread (D:\AC4-ROPE), which loads the Jackdaw rope from the game
  files. This branch does not spawn ropes (F9 rope clone and the SwingRope auto clone removed 2026-12-13).
  `objsdk::Spawn` can still clone any placed entity if that thread wants a second route.
- Risk [unverified]: navigation zones (Beam/ClimbCustomNavigationZone) may be registered with the
  navigation system by the group/cell loader rather than by AddEntity. If the F9 clone renders but cannot
  be climbed, the next RE step is the nav-zone registration call from the group add path.
- Bending a rope between two arbitrary points needs RopeComponent/SwingRopeComponent field RE (length,
  anchors); not done.

## 6. Hooks in the dev build (probe)

`[Dev] ObjectProbe=1` hooks Instantiate (0x527BA0) and QueueAdd (0x5A8A80) with 1024-record ring buffers
and logs `[ObjProbe] new INST/ADD ret ... | EntityClass:comp1,...` once per (kind, return, description).
0x5A8AC0 is avoided because `ship.cpp` already hooks it.

## 8. AC4BFMP.exe (rule 4)

METHOD: SP byte signatures searched in the MP idb (`find_bytes`), then class-name string -> class info ->
vtable route for FXSpawnedEntity and SpawnObjectParams. COVERED: whole MP image for the 4 SP patterns
(Instantiate, WorldAdd, QueueAdd, flag-or sequence `83 4? ? 04 83 4? ? 08 81 4? ? 00 00 80 00`).
NAMES: FXSpawnedEntity (string 0x141D180, rec 0x18E7388, vt 0x141F1BC), SpawnObjectParams (string
0x13A5400, vt 0x13A6B24).

Result: none of the SP signatures exist in MP (0 hits each), but the same pipeline is there with other
code: FXSpawnedEntity slot 8 = sub_C291C7 (same pooled/instantiate shape, pool free mark at +0xCC instead
of +0xBC) instantiates through **sub_B1A741** = clone sub_8ECE8B(src, 0) + flags sub_B16122 (+0x60 |= 1|2|
0x40000). sub_613C02 shows the full MP triple: sub_B1A741 -> sub_40B7EA (place) -> sub_B1E4DD(world, ent,
0xFFFF). sub_B1A741 has 30 callers. Conclusion: engine-wide model, binary-specific signatures and layout;
the SP SDK does not run on MP.

## 9. Live test oracle and results

Build: DevTools, `[Dev] ObjectProbe=1, ObjectSpawnTest=25`, copy `D:\AC4-SPAWN\game`, launcher
`D:\AC4-SPAWN\Launch AC4 ObjectSpawn.bat`.

Per spawn PASS iff, 1 s later: `WorldOf(clone) == world` AND `MemberCount >= 1` AND position error
<= 0.10 m. Control: smoke template (GamePlaySettings+0x474+0x540) 2 m ahead. Classes tried: nearest
Breakable, Ladder, Beam, Destruction, Haystack within 120 m. Log line `[ObjTest] totals pass/fail`.
Manual: F10 removes the last clone. Play actions for the logger: fire pistol, smoke bomb, break a barrel, open loot.

Results (2026-12-14, I ran it myself; launched directly from the exe, booted with the pilot bridge):
- In-game gate: `[ObjSDK] gate PASS (6 entries)` both runs (WorldRemove at_va ok, hits 0 in the in-process scan).
- Run 1: control smoke-template spawn PASS in the loading room and in the world (2/2, err 0.000 m). Name filter
  found no Breakable/Ladder/Beam/Destruction/Haystack component class within 120 m of the start (4,239 scanned):
  those names are not component class names on this beach, which is a filter limit, not an absence.
- Run 2 (class list widened): 6/6 PASS on clones of placed objects: BarrelSound barrel, Pickable prop,
  Domino entity (DominoComponent + **SwingRopeComponent** + FX), ChainBlade prop, ImpactSplash barrel, plus the
  smoke control. Worst position error 0.010 m. Game stayed up about 60 s after the clones; closed by me.
- Not checked: whether a cloned rope-bearing entity can be climbed (rope dart thread owns that), and the
  visual: the one frame taken did not show the clones in view, so there is no visual confirmation.

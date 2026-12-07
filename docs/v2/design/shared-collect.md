# Shared chests and collectibles (`[Coop] SharedCollect`, 2026-12-07)

Goal: when one player opens a chest or picks up a collectible (chest, animus fragment, sea shanty, treasure map), the
partner's copy opens / takes the same object, and the reward lands on both players. Each copy runs the engine's own open
path, so each copy's own player gets the engine's own reward (no inventory writes of ours).

Static RE: IDA 9.3 on `D:\AC4-RE\ida\AC4BFSP.exe.i64` (AC4BFSP.exe, image base 0x400000), session of 2026-12-07; every
address is a VA there. Every claim below covers **AC4BFSP.exe only**. AC4BFMP.exe (`D:\AC4-RE\ida\AC4BFMP.exe.i64`):
METHOD `find` type string (case-sensitive) over its string cache (80,077 strings); COVERED "GcLCollectableChest",
"CollectableChest", "GcLCollectable", "Collectable": 0 hits each; positive control "S2C_NotifySetTimeOfDay" 1 hit
(0x013963F8), SP "GcLCollectableChest" 2 hits (0x02686D98, 0x027299A0); NAMES: MP has "CollectibleComponent"
(0x013A5260, its own system, not followed). So MP has no GcLCollectable family by name; nothing to borrow from it here.
Prior map: `ops/evidence/world-state-tod-collectables-coord-2026-11-27.md` Q2, `need-re-closure-naval-world-2026-11-27.md` Q3.

## 1. What the engine does (SP)
| what | where | receipt |
|---|---|---|
| a collectible | GcLCollectable vt 0x02716B00 (0x7C), ConcreteLogic +0x70 | deserialiser 0x1A24150 |
| the logic classes | Chest 0x0272BF68 (ChestEntity handle +0xC0), Spawned 0x026F7290 (CollectableEntity +0xE8), Page 0x026FA2B8, Domino 0x026F0AF0, NavalSupplyDrop 0x026F76E0, SpawnedInteractable 0x027135E8; base GcLConcreteCollectable 0x02687960 | class map (`known.py ollectab`) |
| every trigger / typed event to a statechart | `sub_A00FD0(runtime = owner+0x20, Ev*, owner, arg)`, retn 0Ch; callers 0xA014A0 (plain trigger), 0xA01440 / 0xA014F0 / 0xA01580 (typed events) | `xref_query 0xA00FD0`: 4 callers |
| trigger indices | minted per process: `sub_9F17B0` = `word_27F63F8++`, called by each class's builder on its first object | 0x9F17B0 |
| the chest statechart | builder `sub_1C584F0`: 18 triggers stored at 0x04E3D46C..0x04E3D4B0; transitions `sub_9F1610(0, from, trig, trig, to)`; typed reactions `sub_9F1540(rec, 0, state, evType)` | 0x1C58AE8..0x1C5913E |
| the open request | GcLCollectableChestEvent (class 0x0289A5E8, vt 0x02687938) in three closed states -> reactions `sub_1C59230` / `sub_1C592A0` / `sub_1C8A390` -> chest trigger `*0x04E3D478` (the "open" trigger) | 0x1C5924D, 0x1C592A3 |
| the opened state's enter | `sub_1C64790` (thunk `sub_1C709E0`, state vt slot 0x0272B1EC): lid (`sub_6D25E0`), `sub_1601160(chestEnt)`, the item `sub_692C70`, the reward `sub_FF1800(chest, ent)` (money LCG roll, item list -> adder `sub_19DB360`), then IGcLCollectable ItemCollected `*0x04E27264` | 0x1C648EF..0x1C64919 |
| the reward's receiver | `ent = *(*(*(chest+0x20)+0x70)+0x1E8)->vt[1]()` | the local player on the host (arm-0 run 2: 3 adds mine 1); the guest side is C4 of arm 1 |
| Collected / Lost / ItemCollected | `*0x04E2725C` / `*0x04E27260` / `*0x04E27264` (sub_19CD3A0 order = PS3 order) | Q3 of the 11-27 evidence |
| identity | the logic object's entity position (chest +0xC0 / spawned +0xE8 handle -> entity M41) | equal on both copies (arm-0 run 2: 3 chests); GetObjectID 0x009F0B50 is **not** (510101F445C766EC host vs 014000000F240000 guest, same chest) |

Note: a chest reaches `Collected` also through state v28 (`sub_1C70C80` fires Collected and `*0x04E3D46C`), which is under
another branch of the chart (UNVERIFIED: an already-opened chest at load). So the take signal is **ItemCollected** only
(the opened state's enter), never Collected.

## 2. The rule
- A copy whose own engine fires ItemCollected on a collectible's logic (and that copy did not apply that object from a
  peer in the last 180 s) sends `kCollect` (wire 48): seq, kind, the object's entity position, and the chain of plain triggers that object got
  in the 15 s before (for a chest: up to and including the open trigger), each as the **global its builder stored it in**
  (the chest's table, else the one dword in 0x04DD0000..0x04F00000 holding that index; 0 = unmapped). Indices are per
  process; globals are not.
- The partner finds the object of that kind nearest that position (within 1.0 m) in its heap census (the census restarts and the apply waits up to 60 s),
  reads each global's index in its own process and posts the chain through `sub_A014A0(owner, idx, 0)`; a chest's chain
  always ends with the open trigger. The engine's own states then run on that copy (lid, reward, ItemCollected).
- Each (peer, seq) once; a position sent or applied here (within 1.0 m) is not applied or sent again for 180 s (no echo).
- Not covered: two players opening the same chest within one link latency (both send; each side then skips the other's
  as already taken here).

## 3. Oracle
`docs/v2/evidence/collect-2026-12-07.md` (pre-registered), `tools/scenarios/S-collect.ps1` + `collect_rig.ps1`.

## 3. Collectibles (2026-12-07, run 6)
- Page (sea shanty, GcLCollectablePage 0x026FA2B8): its entity is the handle at +0x144 (found by the census entity scan;
  the chest's +0xC0 found the same way is the positive control). It flies off when a player comes near, so identity is its
  **home**: the first census position since the world loaded, kept per owner; the sender sends the home, the receiver
  matches homes. Its take: ItemCollected then Collected (3 s); for every kind but the chest either signal sends (the recent
  ring drops the second). The relayed chain (15801, 15802 by role) makes the guest's page take its own collect path.
- Spawned (animus fragments): CollectableEntity +0xE8 is 0 until the entity spawns near a player. **Home = the spec
  point** (2026-12-07, `SpecPos`): CollectableSpecification +0x88 (SpawningSpecification, ctor 0x017EA880 -> sub_501D70)
  -> position params +0x28 -> SpawnPositionStaticParams world point as sub_69D090 computes it. Equal on both copies with no
  entity; the entity spawns 1.30 m above it (run 8). Its take: 0x017E0020 posts "player in range" (role 0x04E1B2E8) when
  sub_65A661(entity +0xE8, radius +0xEC) holds; that state's enter sub_17E00D0 fires ItemCollected; Collected follows 7 s
  later. The relayed chain is that one trigger, and it only acts once the receiver's own entity exists (run 10), so the
  receiver holds a Spawned apply until then (15 min cap). Run 11 PASS with C5 (applied 7.8 ms after the take; the
  receiver's entity already existed, so the hold itself is not yet exercised live). A Spawned whose outer never got the
  0x04E36330 trigger is not live in that save (UNVERIFIED why).

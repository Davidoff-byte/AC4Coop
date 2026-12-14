# Ship crews on a moving deck: native mechanism, why our drive drops them, fix (static RE, 2026-12-10)

Static only. IDA 9.3 on `D:\AC4-RE\ida\AC4BFSP.exe.i64` (imagebase 0x400000) and `AC4BFMP.exe.i64`; nothing written to
either database. Code refs are `ref/AC4Coop-sail` branch rewrite/v2 as checked out today. "V" = read this session in the
IDB or the source. "D" = taken from a project doc and not re-read here (the doc is named). UNVERIFIED = labelled lead.

## Question

The owner reports ship crew falling out of ships. How does the engine keep a crew member (sailor, officer, gunner) on a
moving deck, what in our drive (hull matrix written with the ship's drive off; crew replicas written in world space)
breaks it, and what is the fix?

## Findings (verified, with addresses)

### F1. How a crew member gets onto its ship (spawn)

- [V] A crew spawn spec's position params (spec+0x28, `SpawnPositionStaticParams` vt 0x01E5F428 and its siblings) hold a
  local point at +0x10 and an anchor handle at +0x30. `sub_69D090` (V, decompiled): anchor entity = `*handle`; its
  matrix is `anchor+0x10`, or `sub_6BC3A0(anchor+8)` when the anchor has an entity-hierarchy node; spawn point =
  `local x anchorMatrix` (rows +0x10/+0x20/+0x30, translation +0x40 of the entity, row-vector convention). Without an
  anchor the local point is the world point.
- [D, `ops/evidence/ship-identity-2026-11-12.md`, `remaining-spawn-keys-2026-11-27.md`] For ship crews the anchor is the
  **ship entity itself**, class `EntityGroup` (vt 0x01E4A128, class id 1064578342, `known.py`); our spawnkey reports
  them as kind 4 (`v2/engine/spawnkey.h:14,29`, `spawnkey.cpp:76`). So the crew spawn point is ship-local by
  construction; after the spawn nothing on the body keeps that spec link (no field found that maps a body back to its
  spec: not searched beyond `spawnkey`'s capture).
- [V] What a human carries about its ship afterwards is gameplay state, not a transform parent:
  `sub_16DA550(human, 29, 1)` climbs from the CharacterController's hierarchy father (`sub_73EDC0`) up the entity parents
  (`sub_51D580`) and accepts an entity with `(+0x9C & 7) == 3 && ((+0x9C >> 3) & 0x3F) == 29` (the ship kind).
  `sub_16B04F0` then writes `+0xB2C = 0x0101` (m_IsOnShip, +0xB2D), `+0xB2E = flag`, `+0xB30 = ship handle
  (ship+0xC8)` and clears `+0xB58..+0xB70`. Caller: the HumanGround ground step `sub_1D45570` (below). The handle is
  derived from the physics father, so it is a consequence of standing on the deck, not what holds the body there.

### F2. How a crew member stays on a moving deck (the native carry)

It is the **physics hierarchy**: the body's CharacterController (CC) is a hierarchy child of a ship physics component,
and every move of the ship's entity matrix with `updatePhysics = 1` pushes the ship's motion into the child CC. This is
the mechanism `docs/v2/design/walk-partner-ship.md` §1 documented for the player; this pass re-read each step and found
that nothing in it is player-specific.

| step | VA | reading (V unless marked) |
|---|---|---|
| father pick | `sub_16DE6A0(human, 1, force)` (via `sub_16EC570`) | CC = `sub_5FC130(human+0x108)`; contact entry `sub_625DE0`; entry component +0x2C is kept only if the handle at +0x34 resolves to an object whose +0xCC == +0x30; refused if `sub_4F9990(comp)`; `sub_7437A0` sets it as CC father; with `force` and no contact the father is cleared |
| who runs the pick | `sub_1D45570` (HumanGround ground step; `this` = HumanGround context, `*this` = Human) | `sub_16EC570(human, 1)` every run, then the ship test F1. Reached from state `sub_1D49FD0`, which is registered by the chart builder `sub_1D634D0` <- `sub_1D65BB0` <- `sub_1D80950` = **slot 15 of the HumanGround context vtable 0x026E8AE8** (data xref 0x026E8B24). Every Human with a HumanGround (`*(Human+0x720)`; guards use it: `engine::fight::Path` reads its FSM) builds this chart |
| other pick sites | `sub_136CC60`, `sub_137C990`, `sub_1375360`, `sub_137C720`, `sub_1577340`, `sub_1B426D0`, `sub_1B818A0`, `sub_1B96AE0`, `sub_1D44E50` | all end in `sub_16EC570(human, 1)` (state functions of human charts; their charts not identified) |
| set father | `sub_7437A0` | D (walk-partner-ship.md step c): handle at child+0x2C; old father vt+0x130 remove, new father vt+0x12C add (AddChild `0x74DAA0`, builds PhysicHierarchy at father+0x24) |
| carry trigger | `Entity::SetGlobalMatrixInternal` 0x528200 | V (on-ship-transforms.md quote, re-read here): component slot 47 on each PhysicComponent **only when updatePhysics** |
| ship slot 47 | `sub_1C80420` (ShipPhysicComponent vt 0x0272D378, slot at 0x0272D434) | `sub_73F150(m)` (rigid body), then `sub_74F750(this)` if `this+0x24`; if `sub_468830(owner)`, `sub_74F750(elem)` for each hull element at `this+0x370` (stride 0x60, u16 count `+0x376`) whose `+0x24` is set; `sub_1C51AD0`; `vt+0x194(this, 0)` |
| hierarchy update | `sub_74F750(comp)` | new = owner matrix (`owner+0x10`, or `sub_6BC3A0(owner+8)` when the owner has an entity node); `sub_74EF20(comp+0x24, &new)`; snapshot (+0x30..+0x6F) = new |
| per-child push | `sub_74EF20` | under lock `dword_2AC29B8` copies the child list; rotation delta between snapshot and new (axis-angle, `acosf/sinf/cosf`); per child: reads the **child's owner entity world position** (`sub_6BC3A0` or +0x10), computes where the father's motion takes it, calls `child->vt[+0x134](&displacement, &rotation)` |
| CC receives | CC vt+0x134 = `0x7B34C0` (CC vtable 0x01E6EE10, slot at 0x01E6EF44) | skipped when `CC+0x530 != 0` (m_PauseHierarchyChanges, hdr) **or** when the owner entity has an entity-hierarchy node (`owner+8`) whose `[+0x54]+0xC` u64 is non-zero; else `CC+0xB0 += displacement` (m_ExtraDisplacement) and the rotation goes to the phantom `CC+0x510` via `sub_BABAB0` |
| becomes motion | `sub_7C97F0` | D (walk-partner-ship.md step h): `CC+0xA0 (velocity) += CC+0xB0 / dt` |

The function that moves crew with the ship is therefore `sub_74EF20` (driven by `sub_74F750`), reached from the ship's
own physics slot 47 `sub_1C80420` inside `SetGlobalMatrixInternal(.., 1)`; D: also from `sub_74F7A0` (rigid-body
post-simulation) and `sub_7CB840` (CC slot 84). It runs **on the thread that writes the ship matrix**.

Second, separate mechanism (V): **entity fathering** `sub_63C470` (Entity::SetFather: local = global x inverse(father
global), queued through `sub_5A5B40` -> `sub_5A53B0`, a 112-byte command ring at `entity+120` under a critical section,
i.e. applied later, not in the call). Ship stations use it: the deck/station chart `sub_1422350` (entry/exit switch)
reaches `sub_13F8850` (case 5), `sub_13EE950` (case 6), `sub_13F8940`, `sub_13F8A00`, `sub_13EED10`, and `sub_13EEF10`
/ `sub_13EEF90` (enter / exit), each calling `sub_63C470(human entity, station entity from *(ctx[35]+0xA0))` and
playing a clip on the skeleton (`sub_6625D0`). Generic detach paths clear both kinds (`sub_1792180`, `sub_19D1890`,
`sub_1BCC910` case 1/0x23: `sub_16DE790(human, 0, 1)` + `sub_63C470(.., 0)`). For an entity-fathered body the world
matrix lives at the hierarchy node (`sub_6BC3A0`: `*(node+0x40)+0x10`), not at `entity+0x10`, and the CC carry above is
skipped (`0x7B34C0` test). So: deck walkers/idlers = physics carry; station users (helm, cannon, swivel family) = entity
hierarchy. Which crew roles use which station chart: not mapped (Next Q5).

### F3. What our drive does, side by side

| | native engine | our guest drive |
|---|---|---|
| hull | ship sim writes the entity, carry runs on the same write | `sync/ships.cpp:333-423` `engine::ship::Drive(b.ent, m, true)` -> `SetGlobalMatrixInternal(m, 1)` (`engine/ship.cpp:141-142`): **the carry runs** for every hierarchy child (good) |
| hull time | now | host now - **AiShipDelayMs 400** (`core/config.cpp:140`, `ships.cpp:334`) |
| partner ghost time | - | host now - **PeerShipDelayMs 250** (`config.cpp:144`, `peership.cpp:535`) |
| crew body (replica) | own AI, CC drives entity, carried | `engine::npc::Take` (`npc.cpp:216-225`): BhvGenericNPC off, `CC->m_DriveEntity = false`; `owned.cpp:848-872` samples the owner's **world** pose at host now - **GuardDelayMs 150** (`config.cpp:139`) and `npc::Drive` -> `SetGlobalMatrixInternal(m, physics)` with `physics = 1` only on a snap (> 5 m, `kSnapM`) or ReplicaHold (scan > 0.75 m off plan) |
| crew stream (owner) | - | `npc::Scan` reads `entity+0x10` (`npc.cpp:136,159`) = world pose; role 23 NavalNPC is a fighter role (`npc.cpp:62`), so every crew member within SyncRadiusM 60 is paired/owned/streamed (`owned.cpp:16,566`); ReplicaSpawn=1 builds a body for an unmatched remote crew member within 40 m (`owned.cpp:769-785`) |

Consequences (each is code arithmetic, V):

1. **Time skew between a crew replica and the hull it stands on.** A replica is placed where the owner's body was at
   T-150 ms; the hull under it is where the owner's ship was at T-400 ms. Relative to the deck the body is displaced by
   `v_ship x 0.25 s` along the ship's motion (2.5 m at 10 m/s; the ships' speeds were not measured here). For the
   partner's Jackdaw crew on the ghost: `v x 0.10 s`. Rolling/turning adds a rotational error the same way. A body
   displaced past the bow or the rail stands over water.
2. **Ownership flips make it worse.** Ownership moves by distance (claim 50 m / release 57 m, `owned.cpp:10`,
   `owners.cpp:144,281`). A host-ship crew member owned by the guest is AI-run on the guest's hull (host T-400) and its
   world pose is replayed on the host at T-150 against the host's live hull: it trails the deck by about
   `v x 0.55 s` (+ one-way latency).
3. **The physics body is not where the visual body is.** With `physics = 0` the write sets `entity+0x10` only.
   CC slot 47 `0x7AF4B0` (V) is what moves the CC to the entity: it copies the matrix into the phantom
   (`*(CC+0x510)+0x18`, position at +0x30) and `CC+0xF0` = position, and it runs **only on physics writes**. ReplicaHold
   cannot see this drift: it compares the scan's `entity+0x10`, which is our own last write, with the plan.
4. **Behaviour off stops the native re-pick.** The father pick (F2) runs from the HumanGround chart; for a taken body
   the project observed that the Ground chart does not run (`owned.cpp` ReplicaDie=2 comment, play54: "the Ground chart
   never stands it up"). So a taken crew member keeps whatever CC father it had at Take, or none.
5. **The carry is computed from the child's entity position** (`sub_74EF20` reads the child owner's matrix), but it is
   applied to the CC's extra displacement. For a taken replica the two differ (item 3), and with `m_DriveEntity` off the
   CC does not write the entity (whether it still integrates is Next Q1). Net effect for the visual body: the carry does
   nothing; only our world write places it.

Why "falling out": items 1-2 put visual bodies off the deck by `v x 0.1..0.55 s`; items 3-5 mean that when a replica is
released to its own AI (ownership flip, owner's stream gone, death path `Release`, `owned.cpp:994-1001`) its CC resumes
from a phantom that is not on the hull's deck. The ground step `sub_1D45570` then finds no flag-4 contact, `force = 1`
clears the father, and the fall check in `sub_1D49FD0` (`sub_1426F00(human, 1.3)` -> state 654) runs. The chain of
addresses is static; the runtime sequence is UNVERIFIED (one probe in Next).

Consistent with earlier observations: v1 B1b (`SHIP-RE.md:304-307`, "I looked at it"): writing a sailing ship's
matrix every frame against its own sim made the crew "fall off". With two writers alternating, each physics write
delivers the jump between the two poses to every child through `sub_74EF20` (`velocity += jump / dt`); that is the
mechanism, the jitter claim itself is UNVERIFIED.

### F4. Confirm / contradict existing docs

- `docs/v2/ARCHITECTURE.md` §6 row "ship crews ... binds by (ship NetId, deck offset) ... carried by the ship": **not
  what v2 does.** `owned.cpp:16` pairs crews "like anyone else" in world space. The architecture row is the right design;
  the code never implemented it.
- `walk-partner-ship.md` §1-2: confirmed; extended here to NPC crews (HumanGround vtable slot 15 builds the same
  chart), and the CC-side receiver `0x7B34C0` skip conditions are added (entity-fathered owner).
- `on-ship-transforms.md` §1.1/§3 (already corrected by `entity-child-list.md`): the father->child push it looked for
  exists, but in the physics hierarchy (`sub_74EF20`), not at `entity+0xDB`.
- `phase4-sea.md` / `sea-ai-2026-11-30.md` ("a replica at z -5 was tracked" with no ship under it): consistent with
  ReplicaSpawn building crew bodies where no local hull carries them.

### F5. Teleporting a ship with its crew

- [V] There is no separate API needed for physics-carried crew: any `SetGlobalMatrixInternal(ship, m, 1)` delivers the
  full jump to every hierarchy child through `sub_1C80420 -> sub_74F750 -> sub_74EF20` (the delta is snapshot -> new,
  however large). Regroup already teleports our own Jackdaw this way (`sync/regroup.cpp:87`). What the CC does with a
  300 m displacement turned into one frame's velocity is UNVERIFIED (L4).
- [V] Entity-fathered station crew follow the ship's entity hierarchy on their own (world = local x father).
- No named ship-teleport routine was found (Negatives N2).

### F6. Crew pose in ship-local coordinates (how to express and re-apply)

- Frame: the **ship entity** (kind 29, `+0x9C`), its `m_GlobalMatrix` at `ship+0x10` (ships are parentless, `+8 == 0`,
  spawnkey kOtherAnchor test). Not the CC father component's owner: that can be a hull-element sub-entity (F2 slot 47
  walks `+0x370`); climb to kind 29 as `sub_16DA550` does.
- Row-vector, translation in M41..M43: `local = (w - t) * R^T`, `qLocal = conj(qShip) * qWorld`; back:
  `w = t + local * R`, `qWorld = qShip * qLocal` (quaternion order per HookMath's convention; check against
  `HookMath::ToMatrix` once, with a unit test).
- Read the ship matrix and the body matrix **in the same scan** on the owner; on the receiver, compose with the hull's
  matrix **as it is displayed this frame** (`engine::ship::EntityMatrix(hull)` in the body's own update), so the crew sits
  on the shown deck whatever delay the hull uses.
- Both copies must have the same hull model: true for class-bound hulls (`ships.cpp` binds by class) and replay hulls
  (built from the host's record); the ghost is a Jackdaw clone (walk-partner-ship.md).

### F7. AC4BFMP.exe

- [V] MP has no naval classes: see N1. It has `BoatController` / `BoatFlow` / `BoatDrivingEventMonitor` (0x14090BC,
  0x14178D8, 0x139C558), nothing named Ship/Naval/Deck/Sail/Watercraft. MP offers no reference for crew on a replicated
  ship.

## Fix recipe

Ordered by cost. F-1 alone removes the dominant term; F-2 is the real fix.

1. **F-1, same clock as the hull (one change, `owned.cpp:848`).** For an entry whose owner pose is aboard (owner flags
   it, or: role 23 and a bound hull / ghost within ~40 m), sample at `hostNow - AiShipDelayMs` (bound AI hull) or
   `- PeerShipDelayMs` (ghost) instead of `- GuardDelayMs`. Removes the 0.25 s / 0.10 s skew (F3.1). Leaves interpolation
   differences and F3.2-F3.5.
2. **F-2, ship-local crew stream (the architecture's own row).**
   - Owner (`owned.cpp` Stream / `guard_wire.h`): if the body's ship is resolvable (`Human+0xB2C` m_IsOnShip and the
     `+0xB30` handle -> a ship entity that has a NetId in `sync/ships` or is our own Jackdaw known to `sync/peership`),
     send `shipNetId` + local pos/quat (F6) instead of world; else world as today.
   - Receiver: buffer local poses (same interp); in `OwnUpdate` (the body's own update, the single writer), map
     `shipNetId` -> local hull (`ships.cpp` g_b bound/replay hull; partner Jackdaw -> peership ghost), compose with that
     hull's current `ship+0x10`, write with **`physics = 1` on every write** while aboard, so `0x7AF4B0` keeps the CC
     phantom on the deck (F3.3). Hull missing -> fall back to world.
3. **F-3, release onto the deck.** Before `npc::Release` of an aboard body: one `physics = 1` write at its ship-local spot
   on our hull, then Release; the HumanGround step (`sub_1D45570 -> sub_16EC570`) re-picks the deck component by contact
   and the native carry (F2) takes over. Never release a body whose phantom is not over the deck.
4. **F-4, crew ownership.** Until F-2 lands, do not flip ownership of an aboard crew member by distance (keep the ship's
   owner as the crew's owner, coop-model "boarding: the boarding player owns the target ship and its crew"). Removes
   F3.2.
5. **Do not** entity-father replicas to the hull with `sub_63C470`: it is queued (`sub_5A53B0` ring), it moves the
   authoritative world matrix to the hierarchy node (`sub_6BC3A0`), which every `entity+0x10` read in the mod
   (`npc::Position`, `npc::Scan`, the stream) would miss, and it disables the physics carry (`0x7B34C0`). Reasoned from
   code; not tried.

Oracle for the fix (to pre-register): two copies at sea beside one host AI ship with crew; for every paired crew body
on the guest, the distance from its position (in the guest hull's frame) to the host body's position (in the host hull's
frame) is <= 0.5 m on 95 % of 0.5 s samples over 60 s while the ship moves >= 100 m; 0 bodies below the hull's deck
height - 2 m; after a forced ownership flip, the released body stays within 1 m of its deck spot for 10 s. Control: the
same run with the fix off must FAIL on the first bar.

## Negatives (METHOD / COVERED / NAMES)

- **N1. AC4BFMP.exe has no ship / naval classes.** METHOD: IDA string-list substring search (`find` type string) for
  `Ship`, `Naval`, `Watercraft`, `Deck`, `Sail`, `ShipPhysicComponent`, `AbstractShipPhysicDriver`, `NavalCrew`,
  `HumanShipDeckData`, `GcLNavalCrew`: 0 hits each in MP (string cache 80,077). Control: `CharacterController` 1 hit in
  MP; in SP the same queries hit (`Ship` >= 5, `Watercraft` >= 5, `NavalCrew` >= 10, `ShipPhysicComponent` 0x1E7E498,
  `AbstractShipPhysicDriver` 0x26EED94, `HumanShipDeckData` 0x26D4C90, `GcLNavalCrew` 0x271464C). COVERED: IDA's string
  list of the whole MP image (strings IDA did not list, e.g. undetected encodings, are not covered). NAMES: string
  presence only. Verdict: NEGATIVE for MP naval class names.
- **N1b. The carry function `sub_74F750` in MP.** METHOD: byte patterns of SP `0x74F750` (32 B with wildcards, and two
  shorter `movaps` runs). SP control 1 hit, MP 0. COVERED: exact-instruction patterns only (a different compile or
  struct offsets defeat them). NAMES: none. Verdict: **UNPROVEN** (absence of the pattern, not of the mechanism).
- **N2. No named "ship teleport" routine in SP.** METHOD: string search `TeleportShip`, `ShipTeleport`,
  `TeleportEntity`, `PlayerShipTeleport` (0 hits); `Teleport` (16 hits, read: TeleportEvent, TeleportCompletedEvent,
  TeleportToShipControlPoint, TeleportPlayer, TeleportOperator...). `ActivityTeleportToShipControlPoint` (vt 0x026BA568)
  slot 15 `sub_13CBA40` read: dispatches to the player's logic slots 17/21/29, not a ship mover. COVERED: SP strings and
  one class. NAMES: name-based. Verdict: **UNPROVEN** that no API exists; F5 shows none is needed for carried crew.
- **N3. Crew culling / despawn by distance or LOD.** Not established. METHOD: `known.py` (Crew/CrewSpawn/CrewDist/
  CrewLOD/CrewVisib/DeckCrew/CrewCount), the prior `need-re-closure-naval-world-2026-11-27.md` Q5 (boarding crew-spec
  cleanup `sub_12E2DE0` is not a distance cull) and `ship-despawn-and-damage-event.md` (`sub_107D1D0` removes ships, not
  crews). COVERED: names and two prior docs; no xref walk of `GcLNavalCrew` (vt 0x02717630) or `LiteCrewNPCAIComponent`
  (vt 0x02722860). NAMES: yes. Verdict: **UNPROVEN** either way; thread unknown.

## UNVERIFIED leads

- **L1.** With `m_DriveEntity` off, the CC phantom (`CC+0xF0`, `*(CC+0x510)+0x18`+0x30) of a taken crew body drifts
  from `entity+0x10` on a moving hull (no physics writes, F3.3); a release then snaps or drops the body. Probe: read both
  every 0.5 s for a taken crew replica while the hull moves; PASS = separation grows with hull travel.
- **L2.** The HumanGround chart does not tick for a body with BhvGenericNPC disabled (project observation, play54).
- **L3.** The carry for bound hulls runs on the tick thread (`ships.cpp` Drive), so `sub_74EF20` calls guest-owned crew
  CCs' `vt+0x134` from that thread while their updates run elsewhere (same hazard as walk-partner-ship.md §2.2).
- **L4.** A large hull jump (pop > 1 m counted by `g_pops`, or a 300 m regroup) becomes one frame of `jump / dt`
  velocity on every carried CC (`sub_7C97F0`); whether the CC sweeps (collides) or teleports is not read.
- **L5.** Entity-fathered station crew (gunners, helmsman): `entity+0x10` may not be their world pose (F2 last
  paragraph); the owner's scan and stream read `+0x10`. If stale, the host streams wrong poses for exactly those bodies.
- **L6.** `sub_12DAC40` (event handler, table 0x0290EC80): appends an entity to a list at `obj+0x1804`, and when
  `obj+0x1800` (an index into a position array at `obj+0x17F0`, count `+0x17F6`) is set, places the entity at that
  position in the frame of entity `*(obj+0x60)` and calls `sub_63C470(entity, *(obj+0x60))`. A "place at deck slot and
  father" routine; owning class not identified.
- **L7.** `0x7B34C0` skip condition: `[owner+8]` node `[+0x54]+0xC` u64 non-zero is read as "has an entity father";
  meaning not confirmed.

## Next static questions

1. `sub_7C97F0` / the CC update: where `m_DriveEntity` is read; does the CC still integrate velocity and extra
   displacement when it is false (decides L1)?
2. Who writes `CC+0x530` (m_PauseHierarchyChanges) and `CC+0x54A` (the `0x7AF4B0` rotation-only branch)?
3. Does disabling BhvGenericNPC (flag 0x4000000) stop the HumanGround tick? Find who calls the HumanGround context
   update and its gate (decides L2).
4. `GcLNavalCrew` (vt 0x02717630, size 0x26C) and `LiteCrewNPCAIComponent` (vt 0x02722860): the crew list owner, crew
   spawn/unspawn, any distance gate, and the thread (N3).
5. Map crew roles to charts: which crew use the station chart `sub_1422350` (entity fathering) vs plain deck idling
   (physics carry); then L5 with a read of `entity+0x10` vs `sub_6BC3A0(entity+8)` on one gunner.
6. Owning class of `sub_12DAC40` (L6) and whether it is the crew placer for a spawned ship.

## Addendum 2026-12-13: floating crew after fast travel (`[Coop] CrewDeckDrawn`, default 0)

Static + saved logs only (no live run). Code at fork/rewrite/v2 88e0c70; IDA `D:\AC4-RE\ida\AC4BFSP.exe.i64`, read-only.

**Cause 1 (evidence in a log).** `deck::Resolve` / `deck::Candidates` take a partner's ghost from `peership::GhostEntity`,
which checks the object is a live ship of this World, not that it is in the world. Live s7 guest
(`local/live-2026-12-12/s7/phase1_log_21332.txt`, asi 58a38487, b409b5c): the host's Jackdaw ghost was built at 249.422 s
and at 249.453 s was "held by our ref alone (27101E80, dist 42)" (PeerShipHold kept it after the engine let go; 12-12
read +0xD0 = 0, not drawn). From 249 s to ~460 s the guest's census logs `[Deck] .. replica on 2 00000000` at up to ~2500
lines / 20 s (~25 bodies at 5 Hz): CrewDeck kept placing the host's crew on that undrawn hull, i.e. on an invisible deck.
- ent+0xD0 [V]: `sub_5A7F20` (World::AddEntity's queue step) `lock xadd [ent+0xD0], 1` at 0x005A7F39; `sub_5A8080`
  (removal queue step) `lock xadd [ent+0xD0], -1` at 0x005A8097.
- Fix (a): a partner ghost is a deck only while `+0xD0 > 0` and no removal of it was queued (RemoveOnce watch,
  `engine::ship::RemoveRequested`). Otherwise `Resolve` returns null, so the existing no-hull path hides its replicas
  until it is drawn again (PeerShipReAdd, or a rebuild), and `Find` names no body as standing on it. Our own Jackdaw
  and AI hulls are gated only by RemoveRequested (their +0xD0 was not measured).

**Cause 2 (code reading, not shown in a log).** After a travel both Jackdaws arrive hull in hull (the reason for
TravelSpread). `deck::Find` names the ship whose box centre is nearest in x/y, so an owner's crew member standing on its
own ship can be named on the other one and placed on that ship's copy on the partner's screen. s7 guest also logs
`replica on 2 00000001` (host-owned bodies placed on the guest's own Jackdaw), which this would produce; it is also what
legitimately host-owned guest crew would produce, so the log does not decide it.
- Human+0xB30 [V]: Human::SetOnShip `sub_16B04F0` writes word +0xB2C = 0x0101 (+0xB2D m_IsOnShip), +0xB2E = flag and
  +0xB30 = the ship's handle record (`ship+0xC8`; record +0 = object). Caller per F1: HumanGround ground step
  `sub_1D45570`.
- Fix (b): an owner's body (`deck::FindFor`, used by `owned.cpp` Stream) is named on the ship +0xB30 resolves to, when
  that ship is a candidate whose box holds the body; else the nearest box as before. UNVERIFIED: that +0xB30 / +0xB2D are
  cleared when a body leaves a ship (the box test bounds a stale value).

Not addressed here: TravelSpread's 80 m move carries our own crew only through the physics carry (`sub_74EF20`, L4
above: one frame of jump/dt velocity, UNVERIFIED); PeerShipWater changes only the ghost's height, and CrewDeck composes
with the hull as drawn at the write, so it moves the crew with it (code reading).

Counters: `[Stats] crewdeckdrawn undrawn=<hull reads refused> engPick=<finds by +0xB30> engOverride=<of those, not the
nearest box>`.

## Addendum 2026-12-14: follow-up (static + rig logs; no live run by this session)

**Rig A/B on 0ecd7e0** (`AC4Coop-sail/local/live-2026-12-13/crew-drawn0|1`, asi df3f191a, RemoveOnce=1, PeerShipReAdd=0,
TravelSpread=0, ~990 s each, 0 crash contexts):
- arm 1 host `phase1_log_24584.txt`: the partner's ghost was rebuilt at 613.172 s and was "held by our ref alone" at
  613.203 s (dist 749 m), until 898 s. `undrawn` rose 29 -> 5888 (the gate refused it ~20 times a second) and no `[Deck]`
  replica line named it. It was 749 m away, past the crew sync radius, so it carried no crew to hide: the gate ran, the
  visible case was not staged. Arm 0 never had a held-alone ghost: no control for that case.
- arm 1 host: `engOverride` rose 0 -> 361 within 186-199 s, the first 13 s after the partner's ghost was built beside us
  after the travel (two hulls overlapping, TravelSpread off): 361 owner finds where the nearest box would have named
  the other ship. That is cause 2 (addendum 2026-12-13) happening. Totals: `engPick` 51020 (guest) / 62266 (host).
- `[Stack]` census lines: arm 0 1876 / 2016, arm 1 1883 / 2052 (guest / host). Not judged (no judge for them).
- krys's live sessions of 12-13 (`live-krys`, `live-krys2`, `live-krys3` = session 3, asi 7dd78c59, c94ad8b,
  14:41-14:57 UTC): CrewDeckDrawn=1, but `crewdeck tx=0 plans=0` and no ghost built: not at sea, so the fix was not
  exercised.

**(a) Human+0xB2C..+0xB30 when a body leaves a ship [V].** The ground step `sub_1D45570` re-picks only when the CC
father changes (`this+495*4`); a kind-29 ship calls SetOnShip `sub_16B04F0`, otherwise `sub_16A12F0(1.5)`.
`sub_16A12F0` (if +0xB2C set) clears the word at +0xB2D (`mov [r+0B2Dh], r16` 0x016A130F: +0xB2D and +0xB2E) at once.
With a grace > 0 it starts a timer at +0xB58 (`sub_408D70`) and keeps +0xB2C / +0xB30. With grace <= 0 it clears +0xB2C
(0x016A134D), drops the +0xB30 record's ref and sets +0xB30 to the empty container 0x04DD5F8C. `deck::FindFor` reads
+0xB2D first, which is cleared the moment the body leaves, so no tightening is needed.
METHOD: byte patterns over the SP image for each write family with disp 0xB2C / 0xB2D / 0xB30: `66 C7`, `66 89`,
`C6`, `88`, `C7`, `89`, `87`, `8D`, `81 /0` (add reg, imm32), `05`. COVERED: AC4BFSP.exe .text, disp32 forms. Writers
found: 0x016B053A, 0x016B054D + `xchg` (SetOnShip), 0x016A130F, 0x016A134D (clear), `C7 [r+0B30h]` in
`sub_16A12F0` 0x016A137A. Not covered: disp8, register-indirect writes after a computed base other than `add`
(`0x01C8F425 add esi, 0B30h` in `sub_1C8F3F0` was found but not read). AC4BFMP.exe: not checked (no naval classes, N1).

**(b) TravelSpread's 80 m move and our own crew [V for the chain, UNVERIFIED for the outcome].** `Drive(mine, m, 1)` ->
carry `sub_74EF20` -> CC vt+0x134 `0x7B34C0`: unless CC+0x530 is set or the body is entity-fathered, it adds the
whole hull displacement to CC+0xB0. The CC update `sub_7C97F0` then does `CC+0xA0 += CC+0xB0 * f`, where f is the float
at `(*(CC+8)+0x5C)+0x8A4`, and runs the step. One 80 m jump is therefore one step at 80 m x f, starting inside the
partner's hull (we spread only within 45 m). What f is (1/dt?) and whether the step sweeps against collision were not
read. Change: `[Coop] TravelSpreadStepCm` (default 0): the same move added to our ship's current pose (the sim's latest
output, so it does not fight the sim) at most N cm a frame, so each carry stays near sailing size.

**Not changed, with reasons.** PeerShipWater only changes the ghost's height, and CrewDeck composes the crew with the
hull as it is at the crew write, so the crew follow it. If the ghost write comes later in the same frame, the crew lag
by one frame of the ghost's eased height (cm). A crew body re-spawned before the ghost is re-added stays hidden by the
gate (Resolve null while +0xD0 is 0).

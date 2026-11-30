# Phase 4: sailing together (plan, 2026-11-30)

Sources: the v2 rewrite plan (each player sails their own Jackdaw), `coop-model.md` section 4, ARCHITECTURE section 9
(S-sea), and two read-only port maps of v1 made today (file:line references below are v1 `src/`).

## What v1 proved, and what it did not

| piece | v1 | evidence | carry over? |
|---|---|---|---|
| AI ship binding | ShipClassBind mode 2: guest hull of the host ship's class, nearest free within 3 km, sticky per host id (`phase1.cpp:6030`, filter `:6168`) | 168/168 bound, mean error 1.3-2.5 m (`naval-s0-2026-11-25.md`) | yes, keyed by NetId |
| missing AI ships | ship SpawnLib replay (`ship_spawn_replay.cpp`, private naval owner, many crash fixes) | T8 7/7, T15 350/350, error 0.36-0.60 m (`spawn-lib-2026-11-28.md`) | yes, with every fix (none of v2's NPC path covers ships) |
| AI ship smoothness | ShipInterp 400 ms, Hermite, `SetGlobalMatrixInternal` 0x00528200 with physics, `m_DriveEntity` off | 0.25 % frames > 15 m/s² vs 50.8 %, pops 0 (s15); 1.20 % over 91 min; 6.68 % in an awake 60 fps run | yes; the awake number decides |
| guest naval traffic | declined at SpawningRequest::Spawn 0x0079B8D0 when the owner vtable is 0x02708E80 | T1 PASS | yes; v2 already hooks 0x0079B8D0 (`engine/spawnkey`) |
| steal (`ShipClassBindSteal`) | takes a hull far from the peer | guest AV 0x00F1813C | **no** |
| the peer's ship (ghost) | a clone of the local ship (`DuplicateShip`, 0x00527BA0) driven from the peer's stream | ghost 0.0 % jerky frames, pops 0 | **not as is**: see below |
| puppet on the ghost deck | deck pose from the packet, composed with the ghost's pose (math, no parenting) | deck slip > 5 cm 20.6 % -> 5.2 % (bar 2 % not met) | yes, after the ghost |
| local water | `sub_1C4FDB0` water height on ShipPhysicComponent | built; live effect never run | yes, measured first |
| sails / hull / helm | CoordSync keyed "key 0 = this machine's own ship" | the owner's "sails tied" regression | **no**: per NetId |

**Why the clone ghost cannot be ported as is** (`ops/evidence/fast-travel-crash-2026-11-26.md`,
`fast-travel-shared-0x100-2026-11-27.md`, `sub52A980-audit-2026-11-27.md`):
- On sea -> Havana, the clone's release faults (`sub_76E0F0`): 5/5 on the guest with clones alive.
- Removing the clone (`World::RemoveEntity`) crashed separately (C11, `FUN_005559f0`), so v1 leaks it.
- Its physics body never enters the world, and its sails cannot show (`+0xA4` null).
- Root causes, static RE of 2026-11-30 (`docs/v2/evidence/ghost-lifecycle-2026-11-30.md`):
  - The fast-travel crash comes from a GuidanceSystem component's `+0x30` object. A process-wide refcounted registry
    shares it between the source and the clone. The old "shared children at `+0x100`" reading is refuted: `+0x100`
    is a matrix.
  - The removal crash comes from v1's own `+0x5C` pre-write.

## Order (each slice: flags default 0, a pre-registered scenario, then a decision on the default)

**4a AI ships** (`[Coop] AiShips` + `[Coop] ShipReplay`; S-sea-ai PASS runs 18 and 28, 2026-11-30; crash-context regression G1
PASS runs 26 and 28: crash `0x0134E162` was the puppet build's stale EntityBuilder context, fixed by `[Coop] BuildLock`;
`AiShips`, `ShipReplay` and `BuildLock` default 1 after the S-shipped soak):
- Authority: the host owns world simulation, so AI ships are host-owned, not handed over by distance.
- Identity: a NetId per host ship. The guest binds a local hull of the same class (the v1 mode-2 rule, no steal) or
  builds one by ship replay.
- Drive: the guest drives bound hulls from a 20 Hz kShip stream through the shared interp buffer (`AiShipDelayMs` 400),
  with the v1 writer.
- Traffic: the guest declines its own naval spawns inside the shared area (`GuestShipTraffic=0`).
- Engine work into `engine/ship.*`, with receipts: the naval-list walk, the ship class, the hull pose writer, the
  physics component drive flag.

**4b the peer's Jackdaw (ghost)** (`[Coop] PeerShip`). Static RE done 2026-11-30
(`docs/v2/evidence/ghost-lifecycle-2026-11-30.md`):
- Removal crash: v1's own `+0x5C` pre-write (AddToWorld skips, `+0xC4` stays -1, the erase faults at `0x555A22`).
  Fixed by letting AddEntity set both and removing with `[ent+5Ch]->RemoveEntity(ent)`.
- **Route chosen: 4b-E, an engine-built Jackdaw.** A plain SpawnShipParams with the player template handle
  (`*(PSM+0x48C)` via `sub_469CC0`), submitted with `sub_FCDB00` through the ship replay's naval request owner. A fresh
  build takes the engine's own registry path and teardown order, like every AI ship (section C of the evidence).
- The clone stays the fallback: only with its GuidanceSystem `+0x30` detached and its own (the section C fixup), no
  `+0x5C` pre-write, and S-sea-fast-travel passed.
- Drive (`sync/peership`, `[Coop] PeerShip`): S-sea-ghost PASS run 1 (2026-11-30): ghost 0.12 % jerky frames vs 2.91 % on
  the engine-driven original, 0 pops, 0.02 m mean error, 100 % present on both copies.
- First build: S-ghost-build PASS (run 2, 2026-11-30): class 7, 0 shared components, RemoveEntity and a fast travel with
  it alive, no crash context. The spec's tag array must be cleared before the template is set (run 1).
- Order: the ship replay (4a) first, since 4b-E reuses its request owner and spec hooks; then one DevTools build of
  4b-E against the oracle in the evidence doc (section B); then the drive (the 4a writer) and S-sea-ghost.

**4b-2 the partner aboard** (`[Coop] PeerShipDeck`, `PeerShipWater`, `PeerShipSails`, each default 0; static map 2026-11-30):
- Deck: the kPeerShip record also carries the sender's player matrix in its ship's frame (same tick, same stamp; aboard =
  Human `m_IsOnShipEntity` is the ship, or inside its HalfExtent box). The receiver samples it at the ghost's T and draws
  the body at deck pose x the ghost pose just written (sync/avatar asks `peership::DeckMatrix`).
- Water: v1 ShipLocalWater on the ghost: five samples of `sub_1C4FDB0` (ShipPhysicComponent, `+0x360` ocean, `+0x28C`
  WaterPlaneHeight) give the plane; height = plane + EMA draft, tilt = plane normal; HalfExtent `+0x170` (cidump).
- Sails: GcLShip (`sub_1038330(ent, 0)`, vtable 0x026A34E8) `+0xCC` SailState through the engine setter `sub_1220960`,
  the call the GcLShip event 3 handler makes (0x122E79C). Helm: CaptainAtWheel `+0x39A` logged only. The wheel's spin
  (ShipPhysicComponent `+0x294` RudderAngle, a FloatAverager) has no visual reader found yet.
- Oracle: S-sea-aboard (tools/scenarios/S-sea-aboard.ps1, pre-registered before its first run): P1-P4, deck D, keel K,
  sails SA both ways, 10 min at sea, three fast travels while a ghost is driven (F, R), no crash context.
- **S-sea-aboard PASS (run 6, 2026-11-30)** after runs 1-5 FAIL, with amendments 1-5 each pre-registered before its run
  (`docs/v2/evidence/aboard-2026-11-30.md`). What the runs changed:
  - Sails: the player's sail level is the physics RequestedState +0x314 (A / B at the wheel), not GcLShip+0xCC. It goes
    to the ghost through a detour on ShipPhysicComponent::SetRequestedState (0x0272D500 -> `sub_1CA3BA0`), because the
    ghost's navigation rewrites it every frame.
  - Water: the ghost's draft is our own Jackdaw's, through a 2 Hz filter, because the copies' weather and waves differ.
  - Deck: the body's own update writes the ghost and then the body.
  - Range: the engine culls the ghost around 1.25 km, so ours keeps it to 1.15 km and builds it within 1 km.
  - 4a fix found here: `ShipReplaySettleMs` (crash 0x01A64ADA when a replay build fired into a world a fast travel
    was loading).
- Open: crash 0x00539D6E (run 5, once, unexplained); the wheel's spin; the defaults (S-shipped soak).

**4c ship state per NetId:**
- sails, hull and helm for AI ships and for the ghost;
- the ghost's sails need its `+0xA4` (RE).

**4d S-sea in full** and a 30 min soak at sea.

## Oracles (ARCHITECTURE section 9; each pre-registered in its scenario before the first run)

**S-sea-ai (4a):** both copies at sea (`tools/sea_route.ps1`), display awake at 60 fps.
- A1 jitter: on the guest, bound AI hulls have <= 1 % of frames over 15 m/s².
- A2 identity: >= 90 % of the host's ships within 1 km are bound on the guest, mean error <= 1 m.
- A3 no guest-only ships: 0 guest-only naval hulls within 1 km after the first 60 s.
- A4 water: bound hulls' keel within 0.5 m (p95) of the guest's local water line, measured against a natural ship.
- A5 alive: 10 min, no crash.
- Control: `AiShips=0` on the same route (A2 / A3 fail by design).

**S-sea-ghost (4b):** ghost jitter <= 1 %, pops 0, deck slip > 5 cm <= 2 %, keel within 0.5 m, alive 10 min.

**S-sea-fast-travel (4b):** three sea -> Havana fast travels with the ghost alive: no crash, no crash context.

**S-sea-sails (4c):** sail changes on either copy reach only that ship's NetId on the other copy, A/B both ways.

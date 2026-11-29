# The co-op model for AC4 (2026-11-29): owner and replica, with migration

Decision: every synced thing has exactly one **owner** (the machine that simulates it natively) and a **replica**
on every other machine (driven from the owner's stream, never deciding). Ownership of NPCs and AI ships **migrates**
between players by distance, with a fight override. Damage and other state changes on a replica become requests to
the owner. Crowds are not synced. This replaces "the host owns every guard" (ARCHITECTURE.md s6) and retires the
stand-in-fighter work of phase 3c.

## 1. Why this model

1. **It is this engine's own design.** `AC4BFMP.exe` (AC4's online multiplayer, same engine) carries a
   master/replica layer: message families `M2R_` (master to replica: `M2R_ReplicateEnterCustomActionState`,
   `M2R_BlendInMasterCoordinator`, `M2R_DefensiveLock`, ...), `R2M_` (replica to master: `R2M_SendApplyDazeEffects`,
   `R2M_ForceLedgeRelease`, ...), `M2A_` / `A2M_`, `S2C_SetMoveReplicationMode`, and an NPC migration service
   `GcLSrvNetworkMigrationNPCMode` / `GcLSrvNetworkMigration` (IDA string scan of the MP IDB, 2026-11-29). The same
   scan of `AC4BFSP.exe` finds none of them (0 matches): the campaign binary does not ship the layer, so we build it.
2. **It is AC Unity's design** (AU-RW, the owner's ACU.exe RE, branches `acu-85-coop-re-plan` / `acu-85-coop-core`;
   not re-verified here): a master per net object, NPC AI on the master, remote players as their own class
   (`HumanReplica`), replicas re-enacting 96 high-level intentions, hand-over by a world-grid radius with hysteresis
   (claim at R-45, release at R-40, R ~ 96 m; an owner inside the radius keeps it; a gone master is replaced within
   3 s; causer requests, owner decides; no state at hand-over), hits on replicas sent to the master
   (`SendFightDamageEventToMaster`), owner-arbitrated attack tickets (`ConflictLoopDirector_RequestTicket_Master`),
   detection ownership (`AwarenessDirector_RequestDetectiveOwnership_RFC`), crowds local. Findings ACU-RE-0091, -0092,
   -0097, -0102, -0103.
3. **Our own runs say so.** 20 S-combat runs tried to make the host's engine fight a stand-in body for the guest:
   it needs a fight team, a nav service, hittable collision, accepted stimulus sources and conflict membership, and
   each fix exposed the next gap (0 guard hits on it in Havana runs 16-20). Meanwhile each game fights its own player
   natively and perfectly (the guest's local soldiers killed it in runs 16-20: 81 FDEs, 5 hits, 3 attackers in run 20).
   AC4's one-player engine fights its local player; ownership moves each fight to the machine whose player is in it.

4. **AC4's fight layer allows nothing else, and AU-RW agrees** (cross-session review, 2026-11-29). AC4's
   `FightManagerv2` (world `+0x8DC`, vt `0x026DB6E0`) has **one target slot per world**, fm`+0x304`: its only writer
   `sub_15E5B70` runs for every new role-7 record without a check, and tokens, slots, distance bands and the engaged
   limit are all computed around it (`ops/evidence/guard-ai/fightmanager.md` s4). Live 2026-11-14 the puppet was the fm
   target, yet its guards stayed at status `+0x2C` = 2; the FM orders an attack only at status 1, which only the guard's
   own statechart (`sub_1397450`, `sub_1625590`) sets. Fixed host ownership would need a second target slot plus a way to
   drive status 1 for a remote target. AU-RW withdrew its "keep guards on the host" advice (its `combat.md` C1,
   `fight-lifecycle.md` L5) for these reasons. ACU itself has a path that gives an NPC's master role to the fighting
   peer (`FightDirector_RFC_RequestLoadBalanceMigration`, handler `sub_1404AFB50`, ACU-RE-0097). No readable sender was
   found, so it is a supported path, not proven retail behaviour.

The one Unity piece we do not copy is **fight lockstep** (`NetFight`, 30 Hz deterministic input lockstep, ACU-RE-0102):
AC4's SP fight code is not deterministic across machines and has no input lane. Ownership by engagement replaces it:
a guard fights the player whose machine owns it, so every fight is native for the player in it.

## 2. AC4 against the model, mechanism by mechanism

| Mechanism | Unity | AC4 SP today (v1 / v2 evidence) | Plan |
|---|---|---|---|
| Peers, clock, events, state stream | Storm session, mementos + RFCs | v2 net: S-link PASS (0 drops, clock p95 10-14 us), reliable go-back-N events, 20 Hz state | keep |
| Remote player body | `HumanReplica` class (14 overrides) | puppet built from the player's builder, behaviour off, matrix forced on its own update, action copy (alias match 92-97 %, v1; v2 S-foot) | keep; it is the replica |
| NPC identity | placed: data id; spawned: created from a record | host objId keys; guest binds by class + position (Havana: lost 109, wide binds 51 in run 20). v1: spawner key equal on two copies 68/69, SpawnKeyBind 12/12 at 0.0 m, NPC follow builds a body per host key 27/27 | **spawn keys + replica spawn** (phase 3A) |
| NPC AI | on the master | host only | **on the owner** |
| Replica NPC | re-enacts intentions | taken body (behaviour off, drive off), pose + action copy at 20 Hz (kept 91.8 %, S-reload) | keep the copy; intentions are not available in SP |
| Hand-over | radius + hysteresis, owner decides | none | **port `acoop/session.hpp`** (Announce/Claim/Grant, epoch, lower-id tie-break, 75 synthetic checks incl. 20 % loss) |
| Fights | lockstep | host-only; stand-in fighter failed | **ownership by engagement** |
| Attack arbitration | one conflict director per world on its owner; tickets per target handle, any number of targets, 1 per target, 2-4.6 s (ACU-RE-0106, live) | FM attack tokens `sub_161ED30`, byte `+0x370` on the fighter record, <= 2 holders, around the single fm`+0x304` target | **native, on the target's own game**: a guard is owned by the game of the player it fights, so no cross-game ticket arbiter exists |
| Damage on a replica | request to master | built: guest hit -> host applies (S-kills 3/3), host kill -> guest (7/7) | generalise to any peer -> owner |
| Detection / stealth | detection ownership RFC | sight redirect picks the puppet (hundreds of picks per run) | redirect = the trigger that hands the guard to the seen player |
| Crowd | local | local (fighters only synced) | keep local |
| World reload / death | gone master replaced <= 3 s | v2 world generation: bodies forgotten and rebuilt, S-reload PASS | add gone-master claim |
| Own ships | (no ships) | v1 ShipGhost + ShipGhostInterp (pops 0) + PuppetOnGhost | port in phase 4 |
| AI ships | n/a | v1 ShipClassBind 168/168, SpawnLib replay 7/7, ShipInterp, ShipLocalWater built, hull via 0x1225A10 | same ownership core (phase 5) |
| Boarding, forts | n/a | v1 BoardStartGuest built, unexercised; forts not synced | ownership core + world state (phase 5) |
| World state | per system | v1 TimeOfDaySync built (`[ToD] applied=5`), counters built | host authority (phase 6) |

## 3. Rules

**R-own-1 Identity.** A NetId is the same on every machine and never a pointer: placed fighters use the data id
(check: objId equality across two copies for placed bodies), spawned ones the v1 spawn key (world spawn point of a
static-anchored spec, computed without engine calls) or (spawner id, slot) as in ACU (ACU-RE-0113/0114; AC4
`SpawnerComponent` factory `0x79C4F0` per AU-RW `ac4-mapping.md`, UNVERIFIED here). A host fighter with no local match on a
peer gets a replica body spawned from its record through SpawnLib (v1 NPC follow, 27/27). A peer's own fighter with no
NetId inside the shared area is suppressed (despawned, or never spawned: v1 `DisableSpawns`), so no guard exists twice.

**R-own-2 One simulator.** Exactly one machine runs a NetId's AI at any time: its owner releases the local body to its
AI (`npc::Release`), every other machine takes it (`npc::Take`) and drives it from the owner's stream. Measured per
frame as the oracle "AI bodies per NetId == 1".

**R-own-3 Hand-over, by distance.** Unity's rule with AC4's numbers: a peer claims an unowned or far-owned NetId when
it is within the claim radius and the owner is beyond the release radius; an owner inside its radius keeps it; the
owner grants or refuses; epoch + lower peer id break ties. The radii are measured, not copied: AC4's NPC load
distance from a census (the farthest loaded fighter per machine, p95) sets R; start at Unity's 50 / 57 m.

**R-own-4 Hand-over, by engagement (overrides R-own-3).** A guard whose fight focus is player P, or that player P hits
(a damage request), or whose detection starts on P's body (the sight redirect's mode 2 on P's puppet), goes to P's
machine if P has it loaded, after it held that target 1 s. **Engagement latch** (AU-RW's thrash warning; ACU's only
damping is the distance gap): once handed by engagement, the owner keeps the guard until it leaves the fight, its
target dies, or a minimum hold passes (start at 12 s, the same as `kMinFightUs`). While both players fight one guard it
stays with its latched owner; the other player's hits are requests. Expect a short window without attacks after a
hand-over: the new owner's FM has no token or status for the guard, so it re-enters natively (R-own-5).

**R-own-5 Seeding at hand-over.** No full AI state moves (as Unity). The new owner gets the replica's last pose and
the owner's life (already streamed), and, when the guard was engaged with or alerted to the new owner's player, the
new owner posts the native stimuli from its own player to it (sight 8 and fight trigger 257: `stim::PostStim` with the
real player as source, the layout the engine accepts) so its AI picks the fight up locally. A **death latch**
moves with the guard: a dead NetId refuses damage and revival on every machine, and health updates carry a stamp
(newest wins), so an old update cannot undo a death (ACU-RE-0109).

**R-own-6 Requests, owner decides.** Damage, kills, assassination kills and state changes on a replica go to the owner
(the existing kGuardDamage / kGuardKilled paths, now any peer -> owner); the owner applies them through engine paths
and streams the result. A forwarded hit uses AC4's own damage event (AU-RW's D-009 recipe, checked in our IDB
2026-11-29):
1. construct a `FightDamageEvent` (0x170 bytes) with `sub_18C9470` (vt `0x2700720`);
2. fill it with `sub_18B5AC0(evt, 0, kind, &dir16, dword_4E36C9C, attacker)`, which stores dir at `+48`, the attacker's
   handle (`attacker+0xC8`) at `+88` and kind at `+340`;
3. get `comp = victim->vt[+72](victim, 96)`, then call `comp->vt[0]` (can receive) and `comp->vt[1]` (apply);
4. destroy it with `sub_18C95E0`.

The event has no amount field, so the receiver computes the damage (UNVERIFIED). The attacker is the remote player's
puppet, so kill credit and the damage dealer stay right on the owner.

**R-own-9 Missions stay on the host.** Coordinators and objectives never migrate (ACU-RE-0097: no hand-over path
covers them). A guard's owner reports its status to the host's coordinator (ACU-RE-0113 `UpdateNPCStatus` /
`Add_NPC`). Objectives are active, complete or failed, with a reset epoch; older epochs are dropped (ACU-RE-0112).
Escort NPCs follow the guard rules, and their coordinator stays on the host.

**R-own-7 Gone owner.** When an owner leaves the world (reload after death, fast travel, quit), its NetIds go to a peer
that still has them loaded within 3 s; that peer releases its copies to AI. The returning machine rebinds as a
non-owner. Deaths stay native on the dying player's machine; the host keeps the authoritative dead set, so a guard a
checkpoint reload revives on one machine is killed again or stays a corpse there.

**R-own-8 What the watcher sees.** A replica plays the owner's pose and action (the existing copy, alias kept ~92 %);
the other player's body plays that player's actions (blocks, hurt reactions, deaths). Impact FX and hit sounds come from
the owner's damage system and may be missing on the watcher's screen (UNVERIFIED); measured in 3E.

### What 3A/3B measured (2026-11-29, `docs/v2/evidence/identity-2026-11-29.md`)

**Identity**
- **A spawn key is a hint, not an id.** Static spawn points match on two copies (Dry Tortuga S-identity PASS, 15/15),
  but Havana's soldiers come mostly from blob specs (190 of 268 requests), and each copy picks its own spec, class and
  point for the same guard.
- **So identity is a NetId per guard** (the first machine that has it announces it) **plus pairing on every other
  machine:**
  - by exact spawn key, then one cell away, then the same class within 40 m among unclaimed bodies;
  - a higher peer's duplicate NetId merges into the lower peer's.

**Population**
- **Havana frees NPCs ~60 m from the local player**, as single player does. The far machine has no body to drive
  (S-handover H5 unreachable), and ownership by distance (claim 50 m, release 57 m) fits inside that.
- **The engine frees and replaces bodies constantly.** A freed body keeps its NetId for 2 s, so the replacement pairs
  without a hand-over.

**Replica spawn** (`engine/spawnlib`, v1's NPC path):
- It builds a body for another machine's guard that has none here.
- Blob specs are never replayed: their placement crashed the guest in run 6, `sub_19DD110`.
- When the class is unknown it falls back to any fighter class, which looks different until 3E.

**Status**
- **S-handover v4 PASS (run 10, Havana):** no double owner, at most 5 changes per key, at most 1 missing guard, every
  step under 1 m, no crash. Runs 1-9 and earlier oracles are recorded as failed, with each oracle change justified
  there.
- **Not done:** guest-only guards near the host still have no host body unless a replica is built. Suppression of a
  higher peer's own spawns in the shared area is not built.

## 4. Build plan (supersedes phases 3c-3d of the rewrite plan; 0-2, 3a, 3b and S-reload stand)

Every step: static first, pre-registered oracle in the scenario header, ~5 min runs (rig stop file), evidence in
`docs/v2/evidence/`, default 0 until it passes, commit + push.

**3A Ownership core and identity (2 sessions).**
- Port `acoop/session.hpp` into `v2/sync/own` (owner table, Announce/Claim/Grant/Refuse, epoch, tie-break) with its
  synthetic checks in `v2/tests` (incl. 20 % loss, reordering, a peer leaving mid-claim).
- Identity: spawn keys for spawned fighters (port v1 SpawnKeyBind + spawn census), data ids for placed ones, replica
  spawn for the unmatched (port SpawnLib NPC follow), suppression of unkeyed local fighters in the shared area.
- Oracles: unit checks pass; **S-identity**: of the fighters within 40 m of both players, >= 98 % share a NetId on
  both copies, 0 doubled guards (a NetId with two AI bodies, or a local unkeyed fighter in range), Dry Tortuga dock and
  Havana boot saves.

**3B Roles and hand-over (1-2 sessions).**
- Generalise sync/guards' host/guest split to owner/non-owner per NetId; streaming from any owner; Take/Release at a
  hand-over; R-own-3 by distance.
- Oracle **S-handover**: the guest walks from the host to 100 m away and back through a guard group: every guard's owner
  follows R-own-3 with no flapping (<= 2 changes per guard per pass), AI bodies per NetId == 1 every frame, position
  step at a hand-over < 1 m, no crash.

**3C Combat by ownership (1-2 sessions).**
- R-own-4 engagement override, R-own-5 seeding, R-own-6 requests both ways, R-own-7 gone owner.
- Oracle **S-combat v2** (Havana boot save, real pad input): the guest provokes (pistol, sword) a host-owned soldier:
  its owner becomes the guest within 2 s; >= 3 native hits on the guest's player on the guest within 20 s; on the host
  the replica stays within 3 m of the guest's body and plays attack aliases within 0.5 s of the guest-side attacks;
  kills of either player reach both copies; a player's own death and checkpoint reload is allowed (the link check
  ignores presence gaps inside that copy's out-of-world window); <= 1 owner change per guard per fight (latch); arm 0
  (ownership off) keeps today's behaviour (negative control). The same with host and guest swapped.
- Precheck before the run: the D-009 hit from a DevTools key on a host-owned soldier lands like a local hit (life
  drops, the hit reaction plays, the guard turns to the attacker).
- **Status 2026-11-29** (`docs/v2/evidence/combat-own-2026-11-29.md`, S-combat-own runs 1-19):
  - **Hand-over:** 0.04 s every run.
  - **Seed (`OwnConflict=1`):** stimuli 8 + 257 once the released body's behaviour runs. The guard then gets its own
    native reaction (CLReaction, bit 4, FM status 1) within 0.08 s.
  - **Hits on a passive guest by guards it owns:** 2-7 per 25 s. Arm 0 gives 0.
  - **S-combat-own arm 1:** PASS 3 of 9 passive runs by run 22 (run 22 with the replica side). C2 counts the first guard only,
    and that guard steps back after ~2 hits when others join.
  - **Replica side (runs 20-22, C6/C7):**
    - The host's replica stays within 1.00 m of the guest's body (p95 <= 0.62 m).
    - Without a fix, local stand actions covered 2 of 7 attacks (76 % alias kept).
    - With `ReplicaAliasKeep=1`, 6 of 6 attacks play within 0.05-0.11 s (98 % kept).
    - Some aliases never hold on a taken body (`2E69401E`): left for 3E.
  - **Kills (S-kills-own, `docs/v2/evidence/kills-own-2026-11-29.md`):**
    - PASS in run 8: kills by either player reach both copies, whichever copy owns the guard (HH, HG, GH, GG).
    - 17 of 17 kills with a body on both copies read dead on both within 0.13 s; requests are applied by the owner in
      <= 0.026 s; no guard came back.
    - One guard (`0x1A`) lost its host body after a host teleport and got none back. Fixed by `OwnRebody` (S-rebody,
      `docs/v2/evidence/rebody-2026-11-29.md`): the host's own NetIds that the guest owns now pair or replica-spawn like
      the guest's. The control misses 3-5 guards and builds 3 doubles; with the fix, 0 and 0.
  - **Host and guest swapped (S1-S3):**
    - PASS (S2) with `ReplicaHold=1`: the host owned the guard in 0.02 s, took 7 native hits, the guest's replica
      stayed within 0.85 m, and 7 of 7 attacks showed within 0.09 s. The control passes (S3).
    - Without the hold (S1), a replica that had been AI-run drifted 4 m before its hand-over. The hold also passes in
      the original direction (run 23).
  - **3C overall:** passive arm-1 runs 5 PASS of 12. C2 (the first guard steps back after ~2 hits) is the open
    failure mode. All four flags stay default 0.
  - **Native baseline (N5-N8):** a guard fighting on its own machine, with no hand-over, meets C2's bar in 1 of 4 runs
    (ownership: 7 of 12). Path 377 / stage 5 is a native fight-cycle state (7-18 s of every 25 s). So C2's failures
    match native behaviour.
  - **Revised C2/C6/C7 (decided by the owner):** C2R counts >= 2 hits by any guard the provoker owns, the native floor;
    C6R and C7R cover every owned hitter.
    - With all five flags (`OwnCombat`, `OwnConflict`, `ReplicaAliasKeep`, `ReplicaHold`, `OwnRebody`), S-combat-own
      passes in both directions (runs 25, S5).
    - Run 24 (no `OwnRebody`) failed C7R on a hitter the host had no body for.
  - **On by default (owner, 2026-11-29):** the five flags, and the stack they need (`Avatar=2`, `Guards=2`,
    `GuardKeyBind=1`, `ReplicaSpawn=1`), are the code defaults and the shipped ini. S-shipped (the template as it is,
    10 min idle in Havana) PASS: `docs/v2/evidence/shipped-2026-11-29.md`. Combat pass rate with all five: 2 of 2 runs,
    not measured beyond that.

**3D Stealth and detection (1 session).**
- The sight redirect becomes the trigger of R-own-4 (detection on a puppet -> hand to that player); restricted areas
  and notoriety stay per player (local).
- Oracle **S-stealth**: the guest walks into a restricted area held by host-owned guards: ownership moves to the guest
  and the guards' native detection reaction runs on the guest within 5 s; the host's player walking in alone is the
  control.
- **Built differently (owner: "you choose", 2026-11-30): R-own-3b, nearer-player ownership (`OwnNear`).**
  - The trigger:
    - a guard goes to a player's machine when it is within 30 m of that player, at least 5 m nearer to them than to its
      owner's player, for 1 s;
    - there is a 5 s tenure between near hand-overs;
    - a detection start on the owner's player latches the guard for 12 s.
  - Its detection then runs natively, with that player's own zones.
  - The sight redirect is not used. Host-side detection of the guest's body follows the host player's state (v1); AC
    Unity's model needs a second perceivable player that AC4 lacks (AU-RW ACU-RE-0107, static).
  - **S-stealth on Havana rooftops** (land notoriety was a dead end: no soldier-AI reader found statically):
    - baseline PASS (native detection 0.34 s after stepping onto the roof);
    - arm 1 PASS 2 of 3. The failure: guards whose bodies the guest got late from replica builds, one per 1.5 s;
    - arm 0 control PASS 2 of 2 on the fixed build.
    - Evidence: `docs/v2/evidence/stealth-2026-11-30.md`.
  - **Default 1** after S-shipped PASS with it (no near claims there: the players stood together).
  - **Open:**
    - replica bodies still start detections while taken;
    - the replica-build rate limits how fast a guest-side group gets bodies.

**3E Visual parity (1 session).** Guard replica alignment to its target's body, assassination pairs (the victim's
paired animation on the owner after a kill request), hit FX on the watcher if missing. Oracle: alignment p95 numbers plus a
game-only clip for the owner's eye.

**4 Sailing together.** Each player owns their Jackdaw; the ghost is its replica (port v1 ShipGhost, ShipGhostInterp,
PuppetOnGhost, ShipLocalWater) with world-generation safety (v1's clone crash on sea -> Havana transitions). Oracles
as in the rewrite plan (S-sea).

**5 Naval combat, boarding, forts.** AI ships through the same core (identity: ShipClassBind + SpawnLib replay;
owner by distance at sea, engagement = cannon target or a hit), hull damage as requests (0x1225A10), sink and cripple
state from the owner; boarding: the boarding player owns the target ship and its crew; forts: owner by distance, capture
state host-authoritative. Oracle S-naval (rewrite plan).

**6 World and connection.** Host-authoritative time of day, weather, counters (port v1 TimeOfDaySync, CounterSync);
co-op presence only inside the same World (gates, fast travel, interiors: the other player's body leaves and returns);
lobby UX; then the two-machine run (O6/O7).

**7 Cut-over** as planned.

## 5. What stops or changes now

- Off and to be removed after 3C passes: fight-intent replay on the puppet (kFightIntent, fight mode), 257 reposts,
  the shot relay (kGuestLoud), PuppetNav, the guest-hit alert broadcast. Kept: NavNullGuard and SenseOwnerGuard (crash
  guards), the hit watch (oracle counts), the sight redirect (3D trigger), world generation and handle checks.
- `[Coop] Combat` keeps its meaning (guest-started combat) and switches to ownership in 3C.

## 6. Unknowns, and the check that settles each (cheapest first)

| Unknown | Check |
|---|---|
| What `GcLSrvNetworkMigrationNPCMode` does to an NPC in AC4MP (its own replica mode) | static, MP IDB: the service's vtable, fields and what it toggles; compare with our Take |
| How AC4MP drives replicas (`S2C_SetMoveReplicationMode`, `M2R_BlendInMasterCoordinator`) | static, MP IDB |
| AC4's NPC load radius (sets R-own-3) | census on both copies: farthest loaded fighter, p95, Dry Tortuga and Havana |
| Placed fighters' objId equal on two copies | one run: dump host objIds and the guest's local bodies' objIds around the same spot |
| A released copy resumes its AI mid-fight and accepts seeding stimuli from the local player | one run in 3B: release a taken soldier next to the guest and post 8 + 257 from the guest's player |
| Spawned replica soldiers behave (v1 only tried generic NPCs, 20/20) | one run in 3A: SpawnLib a soldier from a host record on the guest |
| Hit FX / sounds on the watcher's screen | 3E clip |
| A D-009 hit applied on the owner counts like a local hit; the runtime value of `dword_4E36C9C` (0 in the image, 1 read, writers unproven) | 3C precheck: one DevTools hit, log the event fields |
| Guards before engagement see the puppet (stealth approach): does the puppet carry a `TargetableComponent` (vt `0x1E455F8`, factory `0x48B970`) like the player? | 3D: walk both bodies' component lists (entity `+40`, count `+46`); attach one with the factory if missing |
| A guard group split across two games (formation leader on the other game) | 3C run with two players in one group; ACU's `GSrvGroupFormation` handlers are unread (ACU-RE-0110) |
| Hand-over during a fight: the no-attack window length | 3C stats: time from owner change to the first native attack |

## 7. Test infrastructure

- Boot saves outside the repo: Dry Tortuga (the owner's current save) and Havana
  (`D:\AC4-RE\saves\havana-checkpoint-20261129-070951`); S-boot restores the owner's save after every run.
- Rigs end the run when done or on a failed precondition (`%TEMP%\ac4_rig.stop`): ~5 min per run.
- Real pad input for provocation (pistol Y, sword X); DevTools fights on a player do not hold (one frame).
- The link check gains a pre-registered exception for a copy's own reload window (S-combat v2 above).

# NPC spawning, identity and suppression (static RE, 2026-12-10)

Binaries: `AC4BFSP.exe` 1.08 (IDB `D:\AC4-RE\ida\AC4BFSP.exe.i64`, session 61ba513f, imagebase 0x400000) and
`AC4BFMP.exe` (IDB `D:\AC4-RE\ida\AC4BFMP.exe.i64`, md5 a82983ac..., 107,356 functions, 762 named). Static only; nothing
in either IDB was changed. Prior work extended, not redone: `docs/evidence/spawn-manager-2026-11-25.md` (request
machinery, live census), `docs/v2/evidence/identity-2026-11-29.md` (keys, pairing, 60 m), `docs/v2/evidence/sea-ai-2026-11-30.md`
(declined requests), `ops/evidence/spawner-classes.md`, `v2/engine/spawnkey.cpp`, `v2/engine/spawnlib.cpp`.

## Question

Host-authoritative NPCs: the guest does not spawn its own fighters (maybe civilians) in the shared area and builds
exactly the host's NPCs. Where do NPCs come from, what decides spawn/despawn, what identifies an NPC on two copies, and
where can the guest refuse its own spawns cleanly without unspawning the bodies built for the host?

## Findings

### F1. One request pipeline, three per-request choke points (SP)

| Stage | VA | Verified behaviour |
|---|---|---|
| factory | `dword_2AC1E88->vt[0x84/4](ctx, spec)` = `sub_F72ED0` | creates the request (vt `0x01E6D77C`) and puts it in the spec's current-request slot (spec+0x3C) |
| source | `sub_79C6C0(req, owner, idlo, idhi)` | req+0x0C = **owner** (the requester's callback interface) |
| **submit** | `sub_79B8D0` (thiscall, no args, returns char; prologue `56 8B F1 8B 06`) | `req->vt[0]` gate = `sub_79B8B0` (owner set and spec live); then req+0x24 = 1 (type spawn), +0x2C = 0, +0x28 = 0, +0x20 = 1 (state queued), `sub_48A390`, `client = req->vt[3]()` (`sub_79BA80`), `client->vt[34]` = `sub_5BCAE0` (append under the client CS) |
| build job | client vt[22] = `sub_5C5770` | state 2; `client->vt[9]` = `sub_5B06E0` builds (via `sub_45E330`); success: `sub_5BC470(req, ent)` (key capture hook), spec listener `*(spec+0x34)->vt[20](ent, spec)`, `owner->vt[3](req, ent)`, `client->vt[3]` = `sub_5B1E90` (world add). **Failure: req+0x20 = 9**, `client->vt[17]`, `sub_480F60` - the engine's own "build failed" path |
| **unspawn request** | `sub_79B920(req, mode)` (thiscall, retn 4; prologue `55 8B EC 56 8B F1`) | req+0x2C = mode, +0x24 = 2, +0x20 = 1, `client->vt[35]` = `sub_5BCB50`: no entity -> state 6 + `sub_480F40(owner, req)`; entity -> `client->vt[13]` = `sub_5BCA40` appends req to **client+0x34** |
| release | `sub_79BA20(req)` | +0x24 = 4, `client->vt[33]` = `sub_5C56C0` |
| **unspawn pass** | client vt[30] = `sub_5B2000` | under the CS: `req = vt[23]` (`sub_5BCD30`: first req in **client+0x34** with state 1), `vt[24]` = `sub_5BF290(req)`: state 2; if entity and req+0x2C == 4 -> `client->vt[4]` = `sub_5B1EB0` (world remove) |

- All 8 spawning-client vtables (`0x1E54A50`, `0x26B9920`, and the six whose slot 22 sits at `0x26830F0`, `0x268BB70`,
  `0x26A94A8`, `0x270B368`, `0x27194B0`, `0x2725E00`) share slots 13 (`0x5BCA40`), 22 (`0x5C5770`), 24 (`0x5BF290`), 30
  (`0x5B2000`), 34 (`0x5BCAE0`), 35 (`0x5BCB50`) (data xrefs, 8 each). Slot 23 is `0x5BCD30` in 5 of them; 3 override it.
- **Correction to `PeerShipKeepFar` (config.cpp:142, ship.cpp:166):** `sub_5BCBE0` appends to **client+0x4C**, not the
  list `sub_5B2000` drains (client+0x34, filled only by `sub_5BCA40`). The only route into the drain is
  `sub_79B920 -> sub_5BCB50 -> sub_5BCA40`. That is why refusing `sub_5BCBE0` refused nothing (runs 2-4).
- `sub_79B8D0`: 11 direct callers (E8), no data xref (not a vtable slot). `sub_79B920`: 16 direct callers, no data xref.
  Indirect calls through a computed register are not enumerated (see Negatives).

### F2. Submitters (all 11 direct callers of `sub_79B8D0`)

| Caller | Wrapper | Requester / owner (req+0x0C) | Evidence |
|---|---|---|---|
| `sub_569560` (cdecl item, owner, ctx, idlo, idhi) | generic | callers: `sub_FCDB00` (57 callers), `sub_696220` (Spawner), `sub_79B820` (data `0x1E6D2F8`, SpawnerComponent vtable), `0x6B241D`, `sub_1600210` (<- `sub_1C815B0`, SceneSpawningSource vtable `0x272B76C`), `0x13CE438` (undefined fn `0x13CE110`) | xrefs |
| `sub_56F8E0` (array) | `sub_FCDB70` (39 callers) | | xrefs |
| `sub_FCDB00` / `sub_FCDB70` | `a1` = GameplayCoordinator, owner = coordinator+0x38 (owner vt `0x026BDE50`), ctx = `*(a1+0x1E8)->vt[1]()` | 96 call sites, almost all 8-byte statechart-state thunks (e.g. `sub_1688A20` <- `sub_168C180`, `sub_167B410` <- `sub_1698E00`, `sub_12FE130` <- `sub_1302B00`): **GcL statechart states spawn through their coordinator** | decompile |
| `sub_1978B50` | CrowdHerder::UpdateSpawningNeeds | owner = herder+8, vt **`0x02708E80`** | string "CrowdHerder::UpdateStep1" in `sub_19792A0` |
| `sub_1954600` | CrowdHerder pending list | owner = herder+8, sets req+0x31 = 1 | called from `sub_19792A0` |
| `sub_7A5100` | by-id spawn (entry `v5[24] == id`), owner = this+0x80 | callers `sub_6BD2F0`, `sub_1A43560` | decompile |
| `sub_16845F0` / `sub_1689F20` / `0x168A903` / `0x168A9F3` | list resubmit (req+0x31 = 1) | `sub_167D4E0` builds the req | decompile |
| `sub_12AD3E0` | data `0x26A94BC` (vtable, class not in map) | | xref |
| `sub_1300410` | <- `sub_1303330` | | xref |

`0x02708E80` is written only by the CrowdHerder ctor `sub_1977A60` and dtor `sub_1978FD0` (xrefs = 2). **Owner vt
0x02708E80 is the CrowdHerder and nothing else.** There is one herder per World (`sub_1977C10` creates it, registry
`dword_4E24D70`/`word_4E24D76`, lookup `sub_194AFB0(world)` with 58 callers); its naval mode is bit 1 of herder+0x138
(counters +0x128 land / +0x124 naval in `sub_1978B50`). So the same herder spawns land crowd and sea traffic.

**Consequence for today's build:** `v2/sync/ships.cpp:886` turns `SetNavalDecline` on for the guest whenever it is in a
World with a live peer (`GuestShipTraffic` default 0), and `spawnkey.cpp:124` declines every request whose owner vt is
`0x02708E80`. That declines **every CrowdHerder spawn on land too**, not only naval traffic. Which land NPCs the herder
makes in Havana (civilians, crowd soldiers) is not measured (UNVERIFIED); the `[Ships]` line's `NavalDeclined` count on
a land run answers it.

### F3. Despawn deciders (all reach the drain only through `sub_79B920`)

| Decider | Path | Rule (as far as read) |
|---|---|---|
| CrowdHerder | `sub_19792A0` -> `sub_1972150` (members from `sub_1C4BDC0`, skips members on the keep list herder+0xA0 and those whose AI `GetEntityAI` 0x6F5F70 `vt[15]` returns true) -> `sub_196FDE0` -> `sub_195F160` -> `sub_79C6C0` + `sub_79B920(4)` | age `sub_1C65DF0(m) > 1000 * cfg+0x48` and density-grid cell vs threshold; `sub_195F160` counts kind 3 role 29 (`+0x9C`) apart |
| Spawner | `sub_696220`: mode `this+0xFC` 1 = `sub_569560`, 2 = `sub_5695B0` -> `sub_79B920(this+0x74)` | the spawner's own mode |
| Notoriety | `sub_13CA0D0` (`0x13CA136`), `sub_13CCEE0` (`0x13CCFCC`) -> `sub_79B920` | naval level 0 with release unspawns the list at logic+256 (notoriety.h) |
| others | `sub_574CF0`, `sub_71F180`, `sub_7A12C0`, `sub_7A8D00`, `sub_7DCA50`, `sub_FE2340`, `sub_1148EE0`, `sub_1600590` (SceneSpawningSource), `sub_194EA20`, `0x5D5329`, `0x168A97B`, `0x17261A9` | not opened |

The ~60 m land load radius is a measured value (identity-2026-11-29, S-handover run 3); no constant for it was found
statically (Negatives N4).

### F4. Identity on two copies

- No engine id identifies a spawn on both copies (spawn-manager s4: spec ObjectID 0, request and coordinator ids minted).
- Static spawn points (SpawnPositionStaticParams, Entity anchor) match 68/69 and are unique; volume/navtarget points are
  data; blob points (SpawnPositionBlobParams vt `0x0270FC58`, created by the position-params factory `sub_1438FE0`
  kinds 3/4, placed by `sub_19DD110`) are picked per copy; ship crews are (ship, local offset) with ships random.
- Blob setters `sub_19C52F0` / `sub_19C5330` are called only from `0x138F76E/0x138F78E` and `0x13CE399/0x13CE3AF`
  (notoriety band). `0x13CE110` (undefined, aligned-frame prologue `53 8B DC`, called from `0x13D2627`) uses the
  player-ship context (`sub_11CE080`, `sub_FB3220`), the herder's naval test `sub_1944CD0` and a notoriety getter
  neighbour `sub_1238FF0`, then submits through `sub_569560` with owner this+0x5C: **the naval hunter spawn
  (UNVERIFIED name)**.
- So identity stays what 3A built: NetId announced by the first owner + pairing (exact key, near key, class within
  40 m). Host-authoritative spawning removes the need for pairing only where the guest no longer spawns its own.

### F5. Civilians and crowds

Gameplay classes on the civilian side exist (class map): `CSrvWitnessPropagation` (vt `0x026B1E38`, 0x5C), `CSrvSnitch`
(`0x02728238`), `CLSnitcher` (`0x02713168`), `WitnessEvent`/`WitnessEventSeed`, `CLCallForHelp` (hash `0xA25CF49F`),
`GcLSrvFleeToCrowd`, and `GcLSrvAIReleasedToCrowdEvent` / `CrowdLifeEntityReleasedToCrowdEvent` (AI bodies handed to the
crowd). Their code was not read: whether a guest-local witness or snitch can alert a guard is UNVERIFIED. With the
ownership model a guest-local civilian can only reach guest-owned guards natively (taken replicas run no AI), so the
risk is a guest-only alert, not a desync of host state. Land notoriety itself is synced (shared-notoriety.md).
Recommendation: civilians stay local; snitches are the one civilian role worth a census before deciding.

### F6. Mission NPCs

Mission and activity actors come from GcL statechart states through their GameplayCoordinator (`sub_FCDB00`/`sub_FCDB70`,
owner vt `0x026BDE50`, the same vt for every coordinator, mission or ambient), from Spawner/SpawnerComponent
(`sub_696220`) and SceneSpawningSource (`sub_1600210`). The coordinator's owner slot 3 (`owner->vt[3]`, the build
callback in `sub_5C5770`) is `nullsub_1` (`retn 8`) for `0x026BDE50`: the coordinator does not learn the body there; it
reads its request (spec+0x3C slot, state +0x20). A declined request stays at state 1 forever (sea-ai run 8: `sub_569560`
ignores the 0 at `0x569599`; `sub_5B06B0` left it in the slot), so a mission state that waits for its actor waits
forever: **suppressing mission spawns on the guest stalls the guest's own mission statechart** (static inference from
the state machine, UNVERIFIED live). Missions stay host-only (R-own-9) or both copies keep their mission actors.

### F7. AC4BFMP.exe

- `GcLSrvNetworkMigrationNPCMode`: class descriptor at `0x1804264` (name ptr at `0x1804284`), id `0xEF4FBD8C`, size
  0x88, alloc stub `0x5934FC` -> ctor `sub_58B546` (vt `0x13A45F4`, base `sub_E9B29C`), init `sub_58B4AD`: a statechart
  with **5 states**. `GcLSrvNetworkMigration`: descriptor `0x1804204`, id `0x320D75D3`, size 0xC8, ctor `sub_58B418`
  (vt `0x13A45CC`), init `sub_58B377`: **8 states**. A second vtable at `0x13A4620` serialises an event of (byte, dword)
  (`sub_57AF1F`, hash `0x82B5FABA` via `sub_E87679`). State bodies not read.
- Message families (strings): `M2R_/R2M_` (master/replica), `M2D_/D2M_` (`M2D_NPCWantsKill`, `D2M_NPCWantsKill`,
  `D2M_RequestSwapSkin`, `D2M_RequestPosition`), `M2A_`, `C2S_/S2C_` (`C2S_FindOrSpawnVipInLimits`, `C2S_SetSpawnState`,
  `M2D_RequestVIP`, `M2D_FindVipGroupAround`, `M2D_FindVIParoundMinMax`). The VIP family *finds* VIPs among existing
  crowd ("Find...Around") or spawns one; registration functions `sub_4C0463`, `sub_4BF90E`, `sub_4CE584` (names only,
  handlers not mapped).
- Reading (UNVERIFIED): MP keeps one session-level director that picks NPC roles from the crowd and asks for spawns by
  message; per-NPC master/replica exists for fight state. Not usable as a code template (Storm session, MP-only
  classes, 0 matches in SP per coop-model.md s1); usable as a pattern: one authority decides, clients ask.

## NPC-source table

| Source | Spawn fn (submit site) | Owner vt (req+0x0C) | Despawn | Cross-copy identity | Suppress point (guest) |
|---|---|---|---|---|---|
| Placed / static spawners (Dry Tortuga crews, posts) | `sub_569560` from `sub_696220` / `sub_FCDB00` | Spawner owner (census: `0x01E60988`, 4) or coordinator `0x026BDE50` | `sub_696220` mode 2 / coordinator | static key 0x53.. exact (68/69) | `sub_79B8D0` decline by key class + spawn point in shared area |
| GcL coordinators (guard posts, ambush `GcLGuardAmbush`, patrol `GcLMTPatrol`, activities) | `sub_FCDB00`/`sub_FCDB70` from statechart states | `0x026BDE50` (129/144 at Dry Tortuga) | coordinator logic -> `sub_79B920` (not traced) | key by position class; blob = hint | decline only ambient (not mission) coordinators: needs a GcL type test on coordinator+0x64 (NOT built) |
| CrowdHerder (land crowd, crowd blobs, sea traffic) | `sub_1978B50`, `sub_1954600` | `0x02708E80` (exclusive) | `sub_1972150` -> `sub_195F160` -> `sub_79B920(4)` | none (random per copy) | **already declined on the guest** (spawnkey `SetNavalDecline`, ships.cpp:886, land included) |
| Notoriety hunters (naval) | `0x13CE110` -> `sub_569560` (UNVERIFIED name) | this+0x5C (vt not read) | notoriety release list -> `sub_79B920` | none (around the player's ship) | decline by owner vt once read |
| Scene / cinematic actors | `sub_1600210` (SceneSpawningSource) | ? | `sub_1600590` -> `sub_79B920` | mission data | never suppress |
| Ship crews | coordinator / ship code, anchor EntityGroup `0x01E4A128` | various | with the ship | (ship NetId, local offset) | follow the ship's owner (phase 5) |
| By-id spawns | `sub_7A5100` | this+0x80 | ? | entry id (UNVERIFIED portable) | not suppressed |
| Player / puppet | not this pipeline (spawn-manager s2: 2 adds per world load at `0x00C0F4F5`) | - | - | - | never |
| Animals | SpawnNPCParams non-humans (19 adds in the census, UNVERIFIED which) | ? | `AnimalUnspawnedEvent` | none | keep local |

## Suppression recipe (guest)

1. **Where:** keep the existing detour on `sub_79B8D0` (`spawnkey.cpp` `DetSubmit`). Returning 0 is the request's own
   "no" (`req->vt[0]` false path); callers ignore it; v1 `DisableSpawns` ran with it (Kamzik build, empty world); v2
   sea-ai runs 8-12 ran with it on the guest, no crash. The request stays at state 1 in spec+0x3C until the spec's next
   submit (spawnlib already treats such a slot as idle, fix 416f7bc).
2. **What to decline** (all must hold): not `t_ours` / `ours`; guest; `tick::InWorld()`; the request's spawn point (its
   key's `PointOf`, or the spec position for keyless) within the shared radius of the host player (start 60 m, the
   measured load radius); the spec is a **fighter spec**; the owner is not a mission requester.
   - Fighter spec: spawnlib learns `fighter` per spec from its first body (spawnlib.cpp:485-490). Declining before the
     first body means the guest never learns fighter specs and replica spawns find none (`noSpec`). So: let a spec's
     first build through, record it, and route that body to pairing (it becomes a host replica or is unspawned in 5).
     Later submits of a known fighter spec in the shared area are declined.
   - Mission requester: decline only owners in an allow-list: CrowdHerder `0x02708E80` (already), Spawner owner, and
     coordinators whose GcL (coordinator+0x64, `GcLAbstract` family) is an ambient type. The GcL type test is not built
     and the ambient/mission split is UNVERIFIED; until it is, leave coordinators alone outside the CrowdHerder.
3. **Never decline** while not in world (boot hang, v1 529BF92B / phase1.cpp:19512) or during loads.
4. **Protect our replica bodies:** NPC replicas are submitted with the engine's spec **and owner**
   (spawnlib.cpp:812), so that requester can unspawn them. Two options, choose one:
   - give NPC replicas the private owner the ship path already uses (`PrivateOwner`, spawnlib.cpp:248-260, owner swap at
     :340), so no engine requester holds their request; or
   - detour `sub_79B920` (16 direct callers, prologue `55 8B EC 56 8B F1`, thiscall(req, mode), retn 4): if req+0x34's
     entity is a body bound to a live host NetId, return without queueing (state unchanged). This is the single entry to
     the drain (`sub_5BCA40` -> client+0x34 -> `sub_5B2000` -> `sub_5BF290`); `sub_5BCBE0` is not.
   - Do not touch `sub_5BF290`: completing the request there without the remove leaves a body no request owns.
5. **Surplus guest fighters** (built before the decline or from unknown specs, unpaired after the pairing grace): unspawn
   through the engine's own path, `sub_79C6C0(req, owner, 0)` + `sub_79B920(req, 4)` as the herder does
   (`sub_195F160`), never `World::RemoveEntity` (the 3/3 crash rule in spawn-manager s3).
6. **Oracle (pre-register before building):** Havana boot save, both players together 3 min: guest-own fighters within
   40 m with no host NetId = 0 at every mark after 20 s; host guards within 40 m of the guest with a guest body >= 98 %;
   declined count > 0 and mission objective state unchanged vs. a control run with the decline off; no crash.

## Negatives

| # | Claim | METHOD | COVERED | NAMES |
|---|---|---|---|---|
| N1 | every submit reaches `sub_79B8D0` from 11 sites | `xrefs_to 0x79B8D0` (SP) | direct code xrefs and data xrefs (0 data) | 11 listed in F2; **not covered:** calls through a computed register, inlined copies of the body; MP not checked |
| N2 | the unspawn drain is fed only by `sub_79B920` | decompile `sub_5B2000`, `sub_5BCD30`, `sub_5BCA40`, `sub_5BCB50`; `xrefs_to` each (SP) | `sub_5BCA40` has 8 data xrefs (client vtables slot 13), 0 code xrefs; `sub_5BCB50` 8 data xrefs (slot 35) | `0x5BCA40`, `0x5BCB50`; **not covered:** other writers of client+0x34 (no field-write sweep: `mov [reg+34h]`, `lea reg,[reg+34h]` families not enumerated) -> **UNPROVEN** as "only" |
| N3 | owner vt `0x02708E80` = CrowdHerder only | `xrefs_to 0x02708E80` (SP) | data refs (2: ctor, dtor) | `sub_1977A60`, `sub_1978FD0`; immediates built arithmetically not covered |
| N4 | no static NPC load-radius constant | none run beyond reading `sub_196FDE0` / `sub_1972150` | herder despawn only | **UNPROVEN**; coordinator / Spawner despawn rules not read |
| N5 | MP NPC replication model | string scan + 2 descriptors + 2 ctors (MP) | names, ctors, state counts | handlers of `M2D_/D2M_/C2S_` not mapped -> **UNPROVEN** |
| N6 | SP has no MP migration layer | coop-model.md s1 string scan (SP, 0 matches) | strings | not re-run here |

## UNVERIFIED

- Which Havana land NPCs the CrowdHerder spawns (and so what today's guest decline already removes on land).
- `0x13CE110` = naval hunter spawn; its owner vt.
- Coordinator ambient vs mission split; that a declined mission spawn stalls the guest's mission (state-machine reading).
- That a requester never resubmits after a decline (sea-ai saw the slot stay at state 1; no timeout path traced:
  `TaskSpawningManagerTimeout` exists only as a hash name).
- Witness / snitch propagation reaching guards.
- MP: what `GcLSrvNetworkMigrationNPCMode`'s 5 states do; whether MP clients spawn NPCs locally or by director message.

## Next

1. One land census (no new code: existing `[Ships]` `NavalDeclined` and spawnkey `SubmitRec.owner`): Havana guest log,
   count declined CrowdHerder requests and the owner vt of every fighter's request -> fills the source table's shares.
2. Read the coordinator GcL type at coordinator+0x64 for each fighter-spawning coordinator (static: GcL vtables in the
   class map) -> the ambient allow-list.
3. Decide replica protection: private owner for NPC replicas (preferred, already built for ships) vs a `sub_79B920`
   detour; then fix `PeerShipKeepFar` to hook `sub_79B920`/`sub_5BCA40` instead of `sub_5BCBE0`.
4. Build the fighter-spec decline behind a flag (default 0) with the oracle in the recipe.
5. MP (optional): map the `C2S_FindOrSpawnVipInLimits` handler from `sub_4C0463`'s table to settle F7.

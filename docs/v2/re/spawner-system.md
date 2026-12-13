# The spawner system, end to end (static RE map, 2026-12-13)

Binary: `AC4BFSP.exe` 1.08, IDB `D:\AC4-RE\ida\AC4BFSP.exe.i64` (imagebase 0x400000), session 80ff4f66, read only
(nothing renamed or saved). This file **consolidates** the spawn notes that already exist and adds what was read today.
Tags: **[V]** read today in the decompile or bytes; **[P]** from a prior note (cited), not re-read today; **[U]** unverified.

Prior notes this supersedes as the entry point (they stay as the detailed evidence):
`docs/v2/re/npc-spawning.md`, `spec-loading.md`, `ship-population.md`, `ship-crew.md`, `entity-lifecycle.md`,
`spec-lifetime.md`; `ops/evidence/spawner-classes.md`, `streaming-spawn-path.md`, `scripted-spawner.md`,
`spawn-params-lead.md`, `remaining-spawn-keys-2026-11-27.md`; `SPAWN-RETHINK.md` §15; code `v2/engine/spawnlib.cpp`,
`spawnkey.cpp`.

## 1. The model in one picture

```
 requester (who wants a body)                spec (what to build)                    client (who builds it)
 ───────────────────────────                 ────────────────────                    ──────────────────────
 GameplayCoordinator (+0x38 owner iface)     SpawningSpecification  vt 0x01E4A278    a SpawningClient object
 CrowdHerder        (+0x08 owner iface)        size 0x60, ctor sub_501D70            (8 vtables, see §4)
 SpawnerComponent / Spawner                    +0x1C  container link ("armed")       vt[22] build job
 NotorietyLogic     (+0x5C)                    +0x24  client key (type svc 3)        vt[30] unspawn pass
 VehicleManager     (+0x10)                    +0x28  position params                vt[34] enqueue spawn
 SceneSpawningSource, by-id, gadgets ...       +0x2C  params array (u16 count +0x32) vt[35] enqueue unspawn
                                               +0x3C  current request slot
          │                                           │                                     │
          └──── sub_569560(spec, owner, ctx, 0, 0) ───┴── factory sub_F72ED0 ── request ────┘
                  = create request + set owner + SpawningRequest::Spawn sub_79B8D0
                                                         │
                         build job (client vt[22] sub_5C5770) once params say "ready"
                                                         │
                   EntityBuilder::BuildEntityWithSelector 0x005FAC00 (template builder + RowSelector)
                                                         │
                       owner->vt[3](req, ent) callback, client vt[3] sub_5B1E90 -> World add queue
```

Everything that puts an AI body (NPC, guard, crew, crowd civilian, AI ship) into the world goes through **one
request pipeline**: one submit (`sub_79B8D0`), one unspawn entry (`sub_79B920`), one build (`BuildEntityWithSelector`).
The player and the co-op puppet are the exception: they are built straight from the player's cached EntityBuilder
(SPAWN-RETHINK §15) and never enter the request pipeline.

## 2. Stage table

| Stage | Function | What it does | Tag |
|---|---|---|---|
| spec ctor | `sub_501D70` (alloc 0x60 via `sub_A085B0`/`sub_4061F0`) | SpawningSpecification, vt `0x01E4A278`, class id `0xFC668456`, record `0x0275C168` | [V] ctor callers; [P] layout |
| register spec | `sub_6B0570(ecx = container, spec)` | sets spec+0x1C, parents children, subscribes the anchor listener. The build dereferences +0x1C unchecked | [P] spawnlib.cpp:796 |
| set spec type | `sub_4FED70(spec, type)` | type 1..5 through the type service `dword_2AC3748->vt[1](3, spec+0x24)`; adds the matching component kinds (`sub_4FB170`) | [V] |
| attach params | `sub_4FEE80(spec, kind, params)` | appends `params` to the spec's params array (+0x2C, count u16 +0x32); replaces the first one if present | [V] |
| first params | `sub_4F33C0(spec)` | returns `spec+0x2C[0]` (0 if none) | [V] |
| spec "type" | `sub_4F33A0(spec)` | `dword_2AC3748->vt[1](3, spec+0x24)`. **Correction:** `ship-population.md` F1 calls this the client lookup; it returns the type value that `sub_F72ED0` hands to the client | [V] |
| position | `sub_E10E50(spec)` -> position params; `sub_6A8B70(t, pos)`, `sub_69A420(t, rot)` | static placement | [V] call sites in `sub_1300410`; [P] `spec-loading.md` F3 |
| create request | `dword_2AC1E88->vt[33](ctx, spec)` = `sub_F72ED0` | `client = sub_4F32B0(ctx)`; `client->vt[1](type)`; `sub_5B06B0(spec)` makes the request (vt `0x01E6D77C`) and puts it in spec+0x3C | [V] |
| set owner | `sub_79C6C0(req, ownerIface, idlo, idhi)` | req+0x0C = owner | [P] npc-spawning F1 |
| **submit** | `sub_79B8D0(req)` SpawningRequest::Spawn | gate `req->vt[0]`, state 1, enqueue at the client (vt[34] `sub_5BCAE0`) | [P] npc-spawning F1 |
| ready test | params vt[24] = `sub_47B620` -> `sub_4706B0` | template handle resolved, nearby cells streamed, selector rows async-loaded (`sub_74EEE0`) | [P] spec-loading F2 |
| build | client vt[22] `sub_5C5770` -> vt[9] `sub_5B06E0` -> params build `sub_46D8E0` -> `EntityBuilder vt[17]` `0x005FAC00` | state 2; success: key capture `sub_5BC470`, spec listener, `owner->vt[3](req, ent)`, world add `sub_5B1E90`; failure state 9 | [P] |
| unspawn request | `sub_79B920(req, mode)` | the **only** route into the unspawn drain (client+0x34) | [P] |
| unspawn pass | client vt[30] `sub_5B2000` -> vt[24] `sub_5BF290` | mode 4 with a live entity: `client->vt[4]` `sub_5B1EB0` world remove | [P] |
| release | `sub_79BA20(req)` | request done, client vt[33] | [P] |
| world add/remove | command queue `sub_5A7F20`/`sub_5A8080`, drained by "::Engine::ExecuteCommands" `sub_5A89A0` | entity alive while a command holds it | [P] entity-lifecycle F1 |

## 2b. Who drives the clients every frame [V]

The AI job graph is built in `sub_663590` (strings "Ai::SpawningManagerUpdate", "SpawningManagerUpdate1/2"). Two jobs run
the spawning clients, between "Ai::NavigationPathingUpdate" (`sub_61F230`) and "Ai::NavigationSteeringUpdate" (`sub_6221D0`):

| Job | Function | Per frame |
|---|---|---|
| SpawningManagerUpdate1 | `sub_455240` | caps from the object at **World+0x924**: +0x18 and +0x1C. If a cap is 1 or less the step runs only one frame in three (`sub_45C1C0() % 3`). Calls `sub_44CF70(mgr, 0, cfg)`, then each client's **vt[28]** (spawn step) until +0x1C clients report work |
| SpawningManagerUpdate2 | `sub_455310` | same caps, `sub_44CF70(mgr, 1, cfg)`, then each client's **vt[30]** (unspawn pass, `sub_5B2000`), then posts the deferred list mgr+0x24 (u16 count +0x2A) to the engine command queue (`sub_5A8A60`) |

The manager holds the client array at +0x08 (u16 count +0x0E) and the World at +0x04. Whether World+0x924 is the
manager's settings object or the manager itself is [U] (the job reads only its two caps).

Same frame graph, useful for the movement work: AIWorldManagersStep1 `sub_1712270`, Step2 `sub_64A680`,
CoordinatorUpdate multi `sub_59BD50` / single `sub_59BCA0`, AfterAIWorldManagers `sub_55DA70`, BeforeAIWorldManagers
`sub_15CACB0`.

## 2c. AC4BFMP.exe (rule 4) [V]

MP has the same class names as strings (`SpawningSpecification` 0x01419E48, `SpawnNPCParams` 0x013A5440, `CrowdHerder`
0x0138568C) and the same job names ("Ai::SpawningManagerUpdate", "SpawningManagerUpdate1/2" at 0x01422E4C..7C). A byte
search for the SP prologues of `sub_79B8D0` and `sub_79B920` (wildcarded branch offsets) finds **0** hits in MP: the code
is compiled differently, so the MP addresses are unmapped. Same design, different bytes.

## 3. Params classes (what to build)

The params factory `sub_1439100(kind)` (only caller `sub_1442130`, itself only reached from data `0x026831C8`) [V]:

| kind | size | ctor | vtable | class (record) | tag |
|---|---|---|---|---|---|
| 1 | 0x100 | `sub_189DFA0` | `0x026FD580` | SpawnPlayerParams (`0x02A19200`) | [V] |
| 2 | 0xE4 | `sub_189E010` | `0x026FD610` | **SpawnNPCParams** (`0x02A19260`) | [V] |
| 3 | 0xA8 | `sub_1121420` | `0x026976F0` | SpawnObjectParams (`0x028CA1A8`) | [V] |
| 4 | 0xB0 | `sub_1588210` (derives from 3) | `0x026D5F88` | SpawnInventoryParams (`0x029A8580`) | [V] |
| 5 | 0x98 | `sub_197B9A0` | `0x0270A538` | SpawnShipParams (`0x02A4A208`) | [V] |
| 6 | 0xA4 | `sub_11EA2A0` (derives from 5) | `0x026A20C8` | SpawnPlayerShipParams (`0x028F1078`) | [V] |

Each name is confirmed twice: the vtable row in `ops/evidence/class-info-map.tsv`, and slot 5 of the vtable is the
descriptor getter whose record name matches (E3b rule; read from the exe bytes).

Both 1 and 2 run the shared base ctor `sub_189DE50` (SpawnCharacterParams, vt `0x026FD4F0` per spawnlib). `sub_1442130`
picks the factory family: 1 = position params (`sub_1438FE0`, blob kinds 3/4 per npc-spawning F4), 2 = spawn params
(above), 3 = `sub_1438E90` (not read).

## 4. Who requests (sources) and who builds (clients)

Sources, from `npc-spawning.md` F2/F6 and `ship-population.md` F2 [P]:

| Owner iface vt (req+0x0C) | Requester | Spawns |
|---|---|---|
| `0x026BDE50` | GameplayCoordinator (+0x38), via `sub_FCDB00`/`sub_FCDB70` from GcL statechart states | guard posts, patrols, ambushes, activities, missions (10,219 of the v1 log lines) |
| `0x02708E80` | **CrowdHerder** (+0x08), one per World, `sub_1978B50` / `sub_1954600` | land crowd **and** sea traffic (bit 1 of herder+0x138 = naval) |
| `0x01E60988` | Spawner / SpawnerComponent (`sub_696220`, mode +0xFC: 1 spawn, 2 unspawn) | placed spawners |
| `0x026E11F8` | VehicleManager (+0x10) | vehicles / boats |
| `0x026BBE08` | NotorietyLogic (+0x5C) | naval hunters (`0x13CE110`, no function boundary) |
| ? | SceneSpawningSource `sub_1600210` | scripted / cinematic actors |
| ? | by-id `sub_7A5100` (owner this+0x80) | ? |
| this+8 | **snare gadget** `sub_1300410` (new, below) | an NPC cloned from a coordinator's spec |

Clients: 8 SpawningClient vtables share slots 13/22/24/30/34/35 [P]. Their install sites (ctor, dtor) [V]:
`0x01E54A50` (`sub_5C52C0`/`sub_5C5360`), `0x026B9920` (`sub_138FCD0`/`sub_139D140`), `0x02683098` (`sub_F72B50`/`sub_F7EEB0`),
`0x0268BB18` (`sub_FFEA10`/`sub_1007660`), `0x026A9450` (`sub_12A0860`/`sub_12A9320`), `0x0270B310` (`sub_1991EF0`/`sub_1996740`),
`0x02719458` (`sub_1A66CC0`/`sub_1A7C4F0`), `0x02725DA8` (`sub_1BE3A40`/`sub_1BF16A0`). Slot 5 is **not** a descriptor
getter on any of them (it is `0x5C58E0`, `0xF7EEE0` or `0x1982900`), so they are not reflected classes and the class map has
no name for them. Naming each client by its owner is open (G2).

## 5. New today: the engine builds an NPC spec from scratch (closes `spec-loading.md` "no engine precedent")

`sub_1300410` (thiscall, called only from `sub_1303330`, reached from the **SnarePlace** gadget handler `sub_1AB89E0`
via `sub_1423930` -> `sub_1306240`) [V]:

```
params = sub_1300270(templateEntity)          // GetComponentsOfType(entity, GameplayCoordinatorComponent desc 0x027AFEF0)
                                              //   -> its spec -> first params (unwrapped if spec type is 4/5)
                                              //   -> params->vt[3](0,0) = Clone, inside DuplicationManager scope
                                              //      sub_A2D5A0(0,1) ... sub_A2F320()
spec   = sub_501D70(alloc 0x60)               // SpawningSpecification
sub_6B0570(spec)                              // register ("armed")
sub_4FED70(spec, 2)                           // spec type 2
pos = sub_4EFD00(spec) ... ; sub_4FB170(spec, 1)
sub_4FEE80(spec, 2, params)                   // attach the cloned params
sub_6A8B70(sub_E10E50(spec), position)        // place it
req = dword_2AC1E88->vt[33](ctx = this+0x160, spec)
if req: sub_79C6C0(req, this+8, 0); req+0x31 = 1 (request owns the spec); sub_79B8D0(req)
else:   sub_6ABF60(spec, 0); sub_A1E800(spec)  // free the spec
```

So "spawn one more of the NPC that entity X is" is an engine-native operation: clone the params of an existing spec, wrap
them in a fresh SpawningSpecification of type 2, place it, submit. This is the route a co-op SDK can call for NPCs
**without** spawnlib's library of learned specs, as long as one live body (or one loaded spec) of the wanted archetype
exists. For an archetype with no live body, `spec-loading.md` F1/F6 gives the template load by 64-bit id (AddLoadTask
`sub_A2A6C0`) and the template set `sub_469CC0(params, &hc)` after clearing tags `sub_415E80(params+0x30)` (proven live for
the Jackdaw, ghost-lifecycle B run 2).

## 6. Radius (closes `npc-spawning.md` N4 for the CrowdHerder)

The CrowdHerder reads its radii from the world's crowd settings object `World+0x904` [V]:

| Getter | Field | Default when the settings object is missing | Callers |
|---|---|---|---|
| `sub_1C0DD10` | settings+0x40 | 15.0 | `sub_19644E0` |
| `sub_1C0DD50` | settings+0x44 | **60.0** (`dword_269D304` = 0x42700000) | `sub_19792A0` (CrowdHerder::UpdateStep1), `sub_198F080`, `sub_199D1F0` |
| `sub_1C0DD90` | settings+0x44, then adjusted by player state (`sub_70E970` GetPlayer -> `sub_6E32A0` -> +0x18C byte) | 60.0 | `sub_19792A0`, `sub_198F080`, `sub_199D1F0`, `sub_1C15C00`, `sub_1C4BDC0` (herder member list) |

The 60 m default matches the measured ~60 m land load radius (identity-2026-11-29). The settings object values in a real
world are data (not read; they may differ from the default). These are the civ thread's hooks `0x01C0DD10/50/90`.
The coordinator and Spawner despawn rules still have no radius read (G4).

## 7. Despawn

All deciders reach the drain only through `sub_79B920(req, mode)` [P npc-spawning F3]. Read so far: CrowdHerder (age
`sub_1C65DF0 > 1000 * cfg+0x48` plus density grid; keep list herder+0xA0; skips bodies whose AI vt[15] says keep), Spawner
mode 2, Notoriety release list. Unread: `sub_574CF0`, `sub_71F180`, `sub_7A12C0`, `sub_7A8D00`, `sub_7DCA50`, `sub_FE2340`,
`sub_1148EE0`, `sub_1600590`, `sub_194EA20`, `0x5D5329`, `0x168A97B`, `0x17261A9`. Ships: `ship-despawn-and-damage-event.md`.
Never remove a pipeline body with `World::RemoveEntity` directly (3/3 crash rule, spawn-manager s3); use
`sub_79C6C0(req, owner, 0)` + `sub_79B920(req, 4)` as the herder does.

## 8. What a co-op SDK can call (static recipe; live parts marked)

| Want | Call | Thread | Status |
|---|---|---|---|
| a copy of a live NPC's archetype at a point | §5 sequence with our own owner iface (spawnlib `PrivateOwner`) | game tick | engine precedent [V]; our use [U] live |
| a copy of a learned spec | `spec->vt[3]` clone `sub_4FECD0` in a duplication scope, `sub_6B0570`, `sub_569560` | game tick | live in spawnlib (ships, NPC replicas) [P] |
| a ship of a template id | `spec-loading.md` F3 + template load | game tick | Jackdaw proven [P]; AI ships [U] |
| an Edward-shaped body (puppet) | cached RowSelector + `BuildEntityWithSelector` + `World::AddEntity` | game tick | live since 2026-10-11 [P] |
| refuse a local spawn | detour `sub_79B8D0`, return 0 | any submit thread | live in spawnkey [P] |
| unspawn a pipeline body | `sub_79C6C0` + `sub_79B920(req, 4)` | game tick | engine path [P] |
| keep our bodies from engine unspawn | own owner iface, or detour `sub_79B920` | - | recipe in npc-spawning §Suppression [P] |

## 9. Gaps still open (the "completely" list)

| # | Gap | Cheapest static next step |
|---|---|---|
| G1 | Spec type values 1..5: names (2 = NPC and 3 = ship/vehicle by use; 1, 4, 5 unknown) | read `dword_2AC3748` service vt[1] family 3 and `sub_4EFCB0` |
| G2 | Name each of the 8 SpawningClients and which spec types it serves | follow each ctor's caller to its owning manager |
| G4 | Coordinator / Spawner / Notoriety despawn rules and radii; the 12 unread deciders | decompile each, one table |
| G5 | Animals: which owner and client (census saw 19 non-human SpawnNPCParams adds) | `AnimalUnspawnedEvent` writers, aviary/animal client |
| G6 | Pooling: whether a released body is reused or freed | follow `sub_5B1EB0` remove and the request release to the entity dtor |
| G7 | MP addresses of the pipeline (names match, bytes do not, §2c) | xref the MP "SpawningManagerUpdate1" string to its job fn |
| G8 | CrowdHerder settings object at World+0x904: class and data values | read its ctor / the world init that sets +0x904 |

## Negatives

| Claim | METHOD | COVERED | NAMES |
|---|---|---|---|
| `sub_1439100` is the only params factory and `sub_1442130` its only caller | `xrefs_to 0x1439100` (SP) | direct code + data xrefs (1 code, from `sub_1442130`); `sub_1442130` has 1 data xref `0x026831C8` | none used. **Not covered:** inlined ctor calls; `sub_189E010` has 3 more direct callers in undefined code (`0x1826FA0`, `0x185F2B3`, `0x185F2CC`), read: they construct SpawnNPCParams **members** of a larger object (vt `0x026FA7E8`), not runtime specs. MP not checked -> UNPROVEN for MP |
| the 8 client vtables are not reflected classes | slot 5 bytes (SP), compared with the E3b getter shape `A1 imm32 C3` / `B8 imm32 C3` | all 8 | none. A class can still have a record without that getter shape (E1 caveat) -> UNPROVEN that they have no class record |

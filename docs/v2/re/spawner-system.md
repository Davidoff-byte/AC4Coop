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
| set spec type | `sub_4FED70(spec, type)` | spec+0x24 = a **strategy params** object made by the type service `vt[0](3, type)`; type 1..6 (§3b). Adds the matching component kinds (`sub_4FB170`) | [V] |
| attach params | `sub_4FEE80(spec, kind, params)` | appends `params` to the spec's params array (+0x2C, count u16 +0x32); replaces the first one if present | [V] |
| first params | `sub_4F33C0(spec)` | returns `spec+0x2C[0]` (0 if none) | [V] |
| spec "type" | `sub_4F33A0(spec)` | `dword_2AC3748->vt[1](3, spec+0x24)`. **Correction:** `ship-population.md` F1 calls this the client lookup; it returns the strategy type (1..6, §3b) that `sub_F72ED0` hands to the client set | [V] |
| position | `sub_E10E50(spec)` -> position params; `sub_6A8B70(t, pos)`, `sub_69A420(t, rot)` | static placement | [V] call sites in `sub_1300410`; [P] `spec-loading.md` F3 |
| create request | `dword_2AC1E88->vt[33](ctx, spec)` = `sub_F72ED0` | `set = sub_4F32B0(ctx)`; `client = set->vt[1](type)` (`sub_1B70370`, §4b); `sub_5B06B0(spec)` makes the request (vt `0x01E6D77C`) and puts it in spec+0x3C | [V] |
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
is compiled differently. Same design, different bytes.

MP job functions, found the same way as in SP (the delegate is stored 0x35 to 0x3E bytes before the name push in the
job-setup function; SP `sub_663590`: fn ref 0x66397B, name 0x6639B9) [V]:

| Job | SP | MP (`AC4BFMP.exe`) |
|---|---|---|
| job setup | `sub_663590` | `sub_C482F3` (name refs 0xC485E6 / 0xC486B1, jobs at this+0x210 / +0x2B8) |
| SpawningManagerUpdate1 | `sub_455240` | `sub_C11556` -> `sub_C0D24F(0)`, `sub_C0D35A(0)` |
| SpawningManagerUpdate2 | `sub_455310` | `sub_C1736B` -> `sub_C0D24F(1)`, `sub_C0D35A(1)`, then posts the deferred list this+0x44 (count +0x4A) |
| manager pass | `sub_44CF70` + client loop | `sub_C0D24F`: pending list this+0x4C walked backwards; client set from `sub_C04F8B(this+8)`, `set->vt[1](type)`, `client->vt[35]` (0x8C, same slot as SP); then each client's vt[25] (pass 0) or vt[27] (pass 1) |

The MP client per-frame slots are 25/27 where SP has 28/30, so MP client vtables are laid out 3 slots shorter before
that point; the unspawn entry slot 35 matches. The 1-in-3 frame throttle of SP `sub_455240` is not in `sub_C11556`
itself (may be inside `sub_C0D35A`, not read).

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

## 3b. The type service `dword_2AC3748` (closes G1) [V]

`dword_2AC3748` is a 4-byte object with vt `0x026831C8`, built in `sub_F8F630` (game init) and stored by `sub_79BAB0`
(`A3 48 37 AC 02`, the only writer besides the clear `sub_79FAA0`; byte search for all 10 `mov`/`push` encodings of the
address). It is a factory keyed by **family**: vt[0] `sub_1442130(family, kind)` creates, vt[1] `sub_1430A10(family, obj)`
returns the kind of an object (compares its slot-5 descriptor with each getter).

| Family | Factory | Kind -> class (size) |
|---|---|---|
| 1 position | `sub_1438FE0` | 1 SpawnPositionStaticParams (0x90), 2 SpawnPositionVolumeParams (0xB0), 3 and 4 SpawnPositionBlobParams (0xB0), 5 SpawnPositionNavigationTargetParams (0x170), 6 none. Writes `(4*kind) & 0x3C` into +0x38 |
| 2 spawn params | `sub_1439100` | §3 table (1 Player .. 6 PlayerShip) |
| 3 strategy | `sub_1438E90`; kind-of `sub_1425940` | 1 BlobStrategyParams (0x1C), 2 SphereStrategyParams (0x2C), 3 SpawnStrategyParams (0xC, the base), 4 SpawnAcquisitionParams (0x8C), 5 CrowdAcquisitionParams (0x5C), 6 NavigationTargetStrategyParams (0x30) |

Names: slot-5 getter -> descriptor -> name pointer, read from the exe with the PE reader (descriptors `0x029A8520`,
`0x02950880`, `0x0277D070`, `0x027A8890`, `0x029F8258`, `0x02950820`; sizes match the allocations). So the "spec type"
is the **strategy** (how a position is chosen), not the archetype kind. The snare uses type 2 (sphere). `sub_4FED70`
cases 4/5 (acquisition) drop the position params when the first spawn params is kind 1 or 2.

MP: the strings BlobStrategyParams, SphereStrategyParams, SpawnAcquisitionParams, CrowdAcquisitionParams,
SpawnPositionBlobParams/VolumeParams/StaticParams are present (`find_regex`, MP idb). NavigationTargetStrategyParams and
SpawnPositionNavigationTargetParams got **0** exact-match hits in MP (case-sensitive regex over the MP string list; not a
proof of absence of the code).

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
no name for them.

### 4b. The client set (closes G2) [V]

One **client set** object (vt `0x02721C10`, 0x20 bytes, ctor `sub_1B7F7C0`) owns six clients. `sub_1B7FC10(ctx)` builds it
and registers it with `sub_4F3270(ctx, set)`; `sub_4F32B0(ctx)` returns it. Its only caller is `sub_F72C70` (the game's
spawning registration, which also runs `sub_1977C10`, `sub_19F3CB0`, `sub_1B0CC30`, `sub_1B45820`, `sub_FF6880`).
`set->vt[1]` = `sub_1B70370(type)` picks the client by strategy type:

| Strategy type | Set slot | Client ctor (size) | Client vt |
|---|---|---|---|
| 1 Blob | +0x08 | `sub_1996740` (0x88) | `0x0270B310` |
| 2 Sphere | +0x0C | `sub_F72B50` (0x6C) | `0x02683098` |
| 3 SpawnStrategy (plain) | +0x14 | `sub_138FCD0` (0x6C) | `0x026B9920` |
| 4 SpawnAcquisition | +0x18 | `sub_1BE3A40` (0x94) | `0x02725DA8` |
| 5 CrowdAcquisition | +0x1C | `sub_12A9320` (0x9C) | `0x026A9450` |
| 6 NavigationTarget | +0x10 | `sub_FFEA10` (0x6C) | `0x0268BB18` |

The other two vtables are bases: `0x01E54A50` (`sub_5C52C0`, the SpawningClient base) and `0x02719458` (`sub_1A66CC0`,
an intermediate that 5 of the 6 ctors call). When `ctx+0x7F8 -> +0x1C` is set (ctx = the ctor argument), the ctor also registers the clients
(`sub_5BCD60` on clients 4 x4 and 5, `sub_43A090` on all six). The client names are ours (from the strategy they serve);
the binary has no name string for them.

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

Client side of an unspawn [V]: `sub_79B920(req, mode)` sets req+0x24 = 2, +0x20 = 1, +0x2C = mode, then
`req->vt[3]` (`sub_79BA80`: set -> client by strategy type) and `client->vt[35]` = `sub_5BCB50` (shared by all six).
`sub_5BCB50` removes a still-queued request from the matching pending list (+0x2C / +0x34 / +0x4C by req+0x24); if the
request already has an entity (req+0x34 handle) it calls `client->vt[13]` `sub_5BCA40`, which appends it to the despawn
list +0x34 (count u16 +0x3A) and notifies listeners at +0x64; with no entity it sets req+0x20 = 6. The despawn pass
`client->vt[36]` `sub_5C5E40` calls `owner->vt[11](req, ent)`, sets req+0x20 = 5, then `owner->vt[12]`, `owner->vt[14]`,
clears a back pointer (`sub_6F5FD0(ent)+0x60 = 0`) and calls `client->vt[2](ent)`. vt[2] is `ret 4` (`0x01243A70`) on 5 of
6 clients; the SpawnAcquisition client's `sub_1BEE710` frees its own tracking record for that entity. The client never
frees the body.

Owner slots on the despawn pass [V] (vt[12] is `ret 4` on all five known owners):

| Owner vt | vt[11] | vt[14] |
|---|---|---|
| `0x02708E80` CrowdHerder | `sub_1970B30` -> `sub_1969D10(ent, 1)`: drops the herder's agent record, decrements the land (+0x114) or naval (+0x118) count, and **pushes the record onto a free list** at herder+0x80 (count u16 +0x86) instead of freeing it | `ret 4` |
| `0x026BDE50` Coordinator | `sub_5917F0` -> `sub_5F4DC0`: fires a delegate list (`dword_2AC1E34`) until one returns other than 2 | `sub_591910` (not read) |
| `0x01E60988` Spawner | `sub_698590` -> `sub_696170(ent)`, then restarts the respawn timer +0xF0 with delay +0xC8 if it is not 0 | `ret 4` |
| `0x026E11F8` VehicleManager | `sub_168D550` (not read) | `ret 4` |
| `0x026BBE08` Notoriety | `0x0054DEB0` (shared default) | `ret 4` |

The body itself leaves through the world remove command: unspawn pass `client->vt[4]` `sub_5B1EB0` -> `sub_423010` ->
`sub_5A8AC0` -> `sub_5A8080` (the queued remove of `entity-lifecycle.md` F1). **G6 answer: on the unspawn path the herder pools its
own agent records and the body is removed (mode 4); bodies are reused only by CrowdAcquisition taking a live crowd member
(§7b).** Negative scope: METHOD decompile of the client slots 2/4/13/35/36,
the five owners' vt[11]/[12]/[14] and the remove chain (SP). COVERED: those functions only; `sub_591910`, `sub_168D550` and
the command drain after `sub_5A8080` not read. NAMES: none used -> a pool inside the entity release (`sub_5A89A0` drain) is
UNPROVEN either way.

All deciders reach the drain only through `sub_79B920(req, mode)` [P npc-spawning F3]. Civ thread findings [P, static unless marked]: per-body test `0x019644E0` always keeps a body inside the inner
radius and keeps it between inner and outer only while on screen; keep test `0x0194E9B0` (keep list herder+0xA0,
count +0xA6, add `0x01958390`, or AI `entity+0xE8 -> +0x1C` vt[15] true; default `0x0169EB60` returns false); six
removal callers skip the keep test (`0x0195F450`, `0x0195F400`, `0x01972010`, `0x0196F200`, `0x01969830`,
`0x019699B0`); removing a crowd body directly crashes in the PickpocketBump family (`0x009F9444`); the 60 m outer edge
is live-confirmed. Read so far: CrowdHerder (age
`sub_1C65DF0 > 1000 * cfg+0x48` plus density grid; keep list herder+0xA0; skips bodies whose AI vt[15] says keep), Spawner
mode 2, Notoriety release list. All 16 call sites of `sub_79B920` (SP `xrefs_to`, code xrefs; 16 found, 3 outside a function) [V]:

| Caller | What it unspawns | mode | Reached from |
|---|---|---|---|
| `sub_5695B0(obj, mode)` | `obj+0x3C` (a spec's request) | arg | generic helper |
| `sub_574CF0(list, mode)` | every spec in a list, via spec+0x3C | arg | `sub_FD8400` |
| `sub_71F180` | each entity handle in `this[3]+0x64`, request found with `sub_48C770` (World+0x70 -> +0x38 map); also copies the handle to +0x78 | `this[3]+0x70` | `sub_72DED0`, `0x72DDA8` |
| `sub_7A12C0(id, mode)` | the by-id table +0x104 (24-byte rows, count u16 +0x10A), row only if row[3] == 1 | arg | `sub_6BD2F0` |
| `sub_7A8D00` | the same table, all rows (teardown) | this+0xE4 | `sub_7A8F40`, `sub_7A8F70` |
| `sub_7DCA50` | every request in `this[3]+0x70`, after clearing a flag on the entity | `this[3]+0x60` | `sub_7E0810` |
| `sub_FE2340(handles, specs, mode)` | specs whose request entity (req+0x34) is in the handle list | arg | `sub_FE6B90` |
| `sub_1148EE0` | all of global `dword_4DECBE0 -> +0x0C -> list +0x100` when this+0x21 is set | 4 | vtable data `0x0269A330` |
| `sub_1600590(ref)` | the source's request this+0xA4 when its last reference goes and the entity exists and this+0xE4 is 0; with no entity it cancels instead (`sub_79B9A0` + this+8 vt[15]) | 4 | `sub_1C76690`, `sub_1C766F0` |
| `sub_194EA20(req)` | one herder request; also zeroes two fields on the body's AI (+0xE8 -> +0x54/+0x5C) | 1 | `sub_12AD3E0` (CrowdAcquisition client range) |
| `sub_195F160` | herder: request in state 4 or 5 (`sub_79C6C0` first); state other than 3 is cancelled | 4 | herder update |
| `sub_13CA0D0`, `sub_13CCEE0` | Notoriety release list | - | Notoriety |
| `0x5D5329` (no function) | `mov ecx,[esi+0xC]; push ecx` | caller field +0xC | not traced |
| `0x168A97B` (no function) | `push 4` after a bool test | 4 | VehicleManager range (`sub_168D550` is its vt[11]); owner not proven |
| `0x17261A9` (no function) | the request at `ent-comp+0x60` (`mov ecx,[eax+0x60]`), the same back pointer `sub_5C5E40` clears | 4 | not traced |

Modes seen: 1 and 4. The mode is stored at req+0x2C, and the unspawn pass `client->vt[24]` `sub_5BF290` branches on it
[V]: **only mode 4 removes the body from the world** (`client->vt[4]`); any other mode ends the request and leaves the
body standing.

### 7b. Body reuse: CrowdAcquisition (part of G6) [V]

`sub_12AD3E0` (the CrowdAcquisition client, strategy 5) does not build bodies first. For each pending spec it asks the
herder for a matching live crowd member (`sub_196E380`, with the spec's acquisition params at +0x3C of the strategy
object); on a hit it calls `sub_194EA20(herderReq)`, which unspawns the herder's request with **mode 1** (so the body
stays in the world) and clears two AI fields, then stores the pair (new request, acquired body) in client+0x70 (count
+0x76). Only specs with no match fall back to a normal submit (`sub_53DA90(req, 5)` + `sub_79B8D0`). So a scripted NPC
that "comes out of the crowd" is the same body handed over, not a new one. This is the one reuse path found; a
free-list of dead bodies was not seen. Ships: `ship-despawn-and-damage-event.md`.
### 7c. G4, the deciders one level up (2026-12-15) [V, SP]

None of the four deciders is a distance test. Each one is a step in a script or a statechart. The data, or a transition,
decides when it runs:

| Decider | Reached from | What it is |
|---|---|---|
| `sub_6BD2F0` (-> `sub_7A12C0(id, mode)`) | data slot `0x01E60F08` | A script node with a mode field `this+0x30`. 0 = spawn by id (`sub_7A5100(set, node+0x60)`, the request kept at node+0x54), 1 = unspawn that id with mode `this+0x34`. Once the request reports state 1, it posts `dword_2AC1E88` vt[41] / vt[42] by node bytes +0x71 / +0x72. A node runs once (node+0x70 latch). |
| `sub_72DED0` (-> `sub_71F180`) | `sub_72ED40` (thunk), data slot `0x01E66B8C` | A statechart state on `this[3]`. It unspawns each handle in owner+0x64 with mode owner+0x70, then leaves through `sub_A014A0(owner, dword_2AC2714)` (state transition). |
| `sub_7DCA50` (-> `sub_79B920` per request) | `sub_7E0810` (thunk), data slot `0x01E708F0` | A statechart state. For every request in owner+0x70 with a live entity, it first sends that entity's statechart `dword_2AC0BD0` when its class bit is set (`off_27B5B94`+16), then unspawns with mode owner+0x60. |
| `sub_FE6B90` (-> `sub_FE2340`) | `sub_1796D30`, data slot `0x026F35E4` | A statechart state. While owner+0x7A (count) is non-zero, it unspawns the specs whose entity is in owner+0x74; otherwise it transitions with `sub_A014A0(owner, owner+0x114)`. |

The owning classes of those slots are not named. `known.py` finds nothing for the four handlers or the slots, and the
tables around the slots run for hundreds of entries, so a backward scan cannot find where each vtable starts. So in SP,
despawns of scripted or managed bodies come from mission and statechart data. Only the CrowdHerder (§6, 60 m) and the
Spawner's respawn timer (§7) are time or distance rules.
Negative scope: METHOD decompile of the 4 deciders, their callers and xrefs (SP). COVERED: those only. NAMES: none.
The 3 sites with no function (2026-12-15) [V, SP]: functions defined at the prologues found by a backward scan
(`define_func`). Each now contains its site:

| Site | Function | What it is |
|---|---|---|
| `0x5D5329` | `sub_5D5290` (0x5D5290-0x5D534D; one caller `0x5D88C7`, which has no function yet) | Works through a 20-byte row list at owner+0x5C (count u16 +0x62), one row per call. For the first row in state 0 or 1, if `sub_464810` finds the row's entity: sends it a statechart event, marks the row 2, and unspawns the row's request with the mode in row+0xC. Otherwise it marks the row 1. A scripted, data-driven list, like the deciders above. |
| `0x168A97B` | `sub_168A790` (0x168A790-0x168AB54; data slot `0x0168D3D4`, VehicleManager range) | Unspawns a vehicle request with mode 4 when its state is not 1 or 2 (and, if `sub_167D0D0` returns an object, its +0x9C test `sub_495F80` passes). It then hands the slot on (`sub_167D5E0`) and frees the old spec (`sub_6ABF60`). **This is a replace or respawn of a vehicle, not a distance rule.** Not decompilable (Hex-Rays fails at the site); read from disassembly. |
| `0x17261A9` | `sub_17260C0` (0x17260C0-0x17261CB; one caller `0x172C437`, which has no function yet) | **The one distance rule found.** A statechart state that takes the body's position (`sub_6BC3A0` world matrix +0x30, w masked to 0) and a target point at `[edi+0x44]`. When the squared distance is below 1.0 (`flt_1E3D7B4`, so within 1 m), it calls a component (`sub_6F5FF0` -> vt[18](0x69) -> vt[52]), unspawns the body's own request (`entity+0xE8 -> +0x60`, `sub_48C770`) with mode 4, then transitions (`dword_4E179B0`). This is "walk to a point, then vanish" (unverified what the point is: a door or exit is the reading, not proven). |

So G4's answer in SP: no despawn-by-distance-from-the-player was found among the 16 sites. The bodies leave by script
step, statechart state, vehicle replace, crowd radius (60 m) or the 1 m "reached its exit point" rule.
Negative scope: METHOD decompile or disassembly of all 16 `sub_79B920` call sites and one level up (SP). COVERED: the
16 sites. NAMES: none. Not covered: indirect calls to `sub_79B920` (a vtable or pointer call would not show in
`xrefs_to`), and MP.

Not done before the table above: the 3 no-function sites; still not done: the Spawner's own despawn distance (none seen in `sub_698590` / `sub_696170`), and MP.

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
| end a request but keep the body (take ownership of a crowd member) | `sub_79B920(req, 1)` as CrowdAcquisition does (§7b); any mode other than 4 leaves the body in the world | game tick | engine path [V]; our use [U] live |
| pick the right client for a spec | strategy type (§3b) -> `sub_4F32B0(ctx)->vt[1](type)` | game tick | [V] |

## 9. Gaps still open (the "completely" list)

| # | Gap | Cheapest static next step |
|---|---|---|
| G4 | **Partly closed 2026-12-15 (§7c): the 4 deciders are script / statechart steps, not distance tests.** The 3 no-function sites are read (§7c): one 1 m "reached its point" rule, one vehicle replace, one script list. Still open: indirect callers and MP. Was: the **conditions** behind each decider in §7 (who calls `sub_72DED0`, `sub_7E0810`, `sub_FE6B90`, `sub_6BD2F0`; the 3 no-function sites); coordinator and Spawner radii | follow each caller one level up; define functions at the 3 sites |
| G5 | Animals, what is left: which spawn source submits animal specs, and whether AnimalActor (ctor `0x01C79050`, one factory caller, from the civ thread [P]) is built by the pipeline's EntityBuilder. Closed [V]: there is **no animal client** (the 6 clients are per strategy, §4b). AnimalAI (vt `0x026DC598`) slot 8 `sub_1650D50` and slot 9 `sub_1650E30` post AnimalSpawnedEvent / AnimalUnspawnedEvent when the body's +0x9C role bits are `(&7)==2 && (&0x1F8)==0x98` (role 19): the event is taken from a pool (`sub_164F8B0` / `sub_164F950`, tracked in `dword_2AC1FBC`), gets the entity handle at +8 (spawned also gets the position, unspawned gets `(flags>>9)&0x3F` at +0xC) and is dispatched with `sub_649F80(event, dword_4DEEDD0+0xC4)`. HuntingManager (vt `0x026AF530`) only listens (listeners at +0x110/+0x120, torn down in `sub_12F8AD0`). Civ thread [P, live]: the animal entity is at `*(actor+0x108)+4`, animals carry CSrvNPCHealth, `GetHuman 0x013905A0` returns null for them | find who calls AnimalAI slot 8 and the factory caller of `0x01C79050` |
| G6 | Pooling, rest: what the remove-command drain `sub_5A89A0` does with the body after `sub_5A8080` (§7 has the client and owner side) | decompile the drain's remove case to the entity dtor |
| G7 | MP addresses below the jobs: submit, unspawn, client set ctor, type service (§2c has the jobs and the manager pass) | from MP `sub_C0D24F`: `sub_C04F8B` -> set vtable -> clients; the type service via its 3-family switch |
| G8 | CrowdHerder settings at World+0x904. Known [V]: a pointer, zeroed in the World ctor `sub_662F00` (0x663157); the herder caches it at herder+0x11C on first use; the getters fall back to 15.0 / 60.0 only when it is null. World is reflected (desc `0x027A2710`), so the pointer is likely set from data (unverified). 29 `mov [reg+0x904], reg` sites exist in SP, none yet tied to World | read World's property table for offset 0x904; then the class and the shipped values |

## Negatives

| Claim | METHOD | COVERED | NAMES |
|---|---|---|---|
| `sub_1439100` is the only params factory and `sub_1442130` its only caller | `xrefs_to 0x1439100` (SP) | direct code + data xrefs (1 code, from `sub_1442130`); `sub_1442130` has 1 data xref `0x026831C8` | none used. **Not covered:** inlined ctor calls; `sub_189E010` has 3 more direct callers in undefined code (`0x1826FA0`, `0x185F2B3`, `0x185F2CC`), read: they construct SpawnNPCParams **members** of a larger object (vt `0x026FA7E8`), not runtime specs. MP not checked -> UNPROVEN for MP |
| the 8 client vtables are not reflected classes | slot 5 bytes (SP), compared with the E3b getter shape `A1 imm32 C3` / `B8 imm32 C3` | all 8 | none. A class can still have a record without that getter shape (E1 caveat) -> UNPROVEN that they have no class record |

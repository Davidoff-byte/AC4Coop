# Ship population and drive: RE (2026-12-10)

Static only. SP = `AC4BFSP.exe` 1.08 (`D:\AC4-RE\ida\AC4BFSP.exe.i64`, imagebase 0x400000), MP = `AC4BFMP.exe.i64`.
Nothing was renamed, commented or patched in either idb. Tags: **[V]** means read in the decompile or bytes of the SP
idb in this pass. **[P]** means it comes from a prior evidence file, cited. **[U]** means unverified.

## Question
1. Which code spawns each kind of AI ship: ambient, hunters, mission, convoy, fort, legendary, harbour, boarding and fleet?
2. For each kind: the despawn rule, the identity across two copies of the same save, and the point where the guest refuses it.
3. What does the engine do when a spawn is refused?
4. What identifies a ship type?
5. Drive: what does writing the hull matrix do, and is there a teleport API?
6. Which knobs control unspawn radius and LOD, and how do we keep host-mirrored ships alive on the guest?
7. Does MP have naval replication?

## Findings

### F1. Funnel
- **Submit.** All spawns pass through `SpawningRequest::Spawn` `0x79B8D0` [V]:
  - thiscall;
  - it runs the `vt[0]` gate, then sets req+0x24=1, +0x2C=0, +0x28=0, +0x20=1;
  - `sub_48A390` appends the request to the owner container `[req+0Ch]+4`;
  - `client=req->vt[3]()` then `client->vt[0x88]` enqueues it.
- **Callers of `0x79B8D0`** (11): sub_569560, sub_56F8E0, sub_7A5100, sub_12AD3E0, sub_1300410, sub_16845F0, sub_1689F20, 0x168A903, 0x168A9F3, sub_1954600 and sub_1978B50. The two bare addresses have no function boundary in the idb; I did not define one (read-only session).
- **cdecl helper.** `sub_569560(spec, ownerIf, ctx, idlo, idhi)` runs the factory `sub_F72ED0`, then `sub_79C6C0`, then `0x79B8D0`.
  - Callers: sub_79B820, sub_696220, sub_609200 (SpawnerComponent), sub_FCDB00 (GameplayCoordinator), 0x13CE438 (NotorietyLogic, no function boundary) and sub_1600210.
- **Factory.** The client is `sub_4F33A0(spec)`, a registry lookup of type 3 keyed by `*(spec+0x24)`.
  - `client->vt[0x28]` creates the request with ctor `sub_79DA40` (vt 0x01E6D77C).
  - Ctor defaults: **req+0x2C=4**; +0x34/+0x38 hold the null handle 0x04DD5F8C.
  - Request layout: +0x0C owner interface, +0x10 spec, +0x20 state (4/5 means built), +0x30 release-on-complete, +0x31 owns-spec.
- **Unspawn request.** `sub_79B920(req,mode)` sets +0x2C=mode, +0x24=2, +0x20=1, then calls `client->vt[0x8C]`. It has 16 callers.
- **Release.** `sub_79BA20(req)` has 10 callers, including `sub_122DF00` (boarding).

### F2. The owner identifies the source
Owner = req+0x0C. It points at an interface embedded inside the manager [V; ctor and layout read]:

| owner iface vt | manager (vt, ctor, size) | iface offset | v1 log count* |
|---|---|---|---|
| 0x026BDE50 | GameplayCoordinator (0x026BDEE0, sub_13E3600, 0x220) | +0x38 (ctx +0x1E8) | 10219 |
| 0x02708E80 | **CrowdHerder** (0x02708F04, sub_1977A60 via sub_1977C10 ← sub_F72C70, one per World, 0x140) | +0x08 | 736 |
| 0x01E60988 | SpawnerComponent (sub_6B22D0 / sub_609200) | n/a | 334 |
| 0x026E11F8 | VehicleManager (0x026E1258, sub_16841A0, 0x148) | +0x10 | 82 |
| 0x01E45990 | base owner (sub_48F590) | n/a | 24 |
| 0x026BBE08 | NotorietyLogic (0x026BBE68, sub_13C3A40, 0x160) | +0x5C (ctx +0x84, vt 0x026BBDE8) | n/a |

\*The counts are all spawns, ships and NPCs together, from the v1 logs [P: sandbox.md O6].

**Correction to the earlier docs:** vt 0x02708F04 is the **CrowdHerder**, not a naval-only manager.
- The string "CrowdHerder" sits at 0x02708F24.
- Its update `sub_19792A0` profiles as `CrowdHerder::UpdateStep1`.

### F3. The CrowdHerder (ambient ships)
- **Batch spawn.** `sub_1978B50` [V] is gated by herder+0x138&1.
  - Picker `sub_1978790`, then the factory `dword_2AC1E88`→vt[0x84], then `sub_79C6C0(herder+8)`, then `0x79B8D0` at 0x1978C95.
  - It builds a **fresh spec per spawn** and sets req+0x31=1 [P: spawn-lib-2026-11-28.md §14].
  - Pending flush: `sub_1954600` (herder+0x90).
  - The count is clamped by `*(*(world+0x924)+0x18)`.
- **Herder member unspawn.** `sub_195F160` calls `sub_79B920(req,4)` (0x195F1C6..0x195F239). It then counts **ship members** (ent+0x9C type 0xE8) at herder+0x130 and **non-ship members** at herder+0x12C [V].
  - So the herder also owns non-ship members.
  - Its items carry SpawnPositionBlobParams 0x0270FC58 [P: spawnkey.cpp].
- **Herder distance cull.** `sub_19644E0` is called from sub_19792A0 at 0x1979614 and 0x19797D5. It measures from the camera/player. A member survives if:
  - `d < Rmin`, where Rmin = `sub_1C0DD10` = `*(world+0x904)+0x40` (ctor default 15.0); or
  - `d < R` and `sub_639650(pos,3)` (visibility/stream test) holds. R = `sub_1C0DD50` = `+0x44` (default 60.0). For ents with ent+0x50&0x1000000, R = `sub_1C0DD90` = min(+0x44, player cap +0x184 when +0x18C is set).
  - Otherwise the member is unspawned via `sub_195F160` [V].
  - Other callers of `sub_195F160`: sub_1972150, sub_196FDE0 (recycle; it also unspawns when `sub_1C65DF0(m) > 1000*(*(herder+0x1C)+0x48)`), sub_196F200, sub_1969830, sub_19699B0, sub_1972010, sub_195F400 and sub_195F450.
  - Runtime values at sea: [U]. The 973–997 m measurement says the effective R ≈ 1000 there [P: naval-2026-12-01.md:130].

### F4. Client far-unspawn: the reason KeepFar refused nothing
- **The drain.** `sub_5B2000` (client vt[0x78], under client CS +4) [V]:
  - `req = vt[0x5C]()`, then `vt[0x60]` = `sub_5BF290(req)`;
  - if the entity exists and req+0x2C==4 (the ctor default), it calls `vt[0x10]` = `sub_5B1EB0`, then `sub_423010`, then **`0x5A8AC0`** (world remove).
  - This is the observed ghost-loss stack 0x5A8AC0 ← 0x5BF2BB ← 0x5B2026 [P: aboard-2026-11-30.md:150-159, naval-2026-12-01.md:130].
- **Eight client vtables** carry `sub_5BF290` at +0x60: 0x1E54A50, 0x2683098, 0x268BB18, 0x26A9450, 0x26B9920, 0x270B310, 0x2719458 and 0x2725DA8. vt[0x5C] differs per client:

| client vt | vt[0x5C] slot addr | selector | rule [V] |
|---|---|---|---|
| **0x0270B310** (herder) | 0x0270B36C → `sub_1991F70` | `sub_198F080` | Walks the released list client+0x4C (count u16 +0x52) for state 4/5. Distance is from `sub_1C27A50(world)+0xC0` (vt 0x02729308, made by sub_1C4B6F0/sub_1C4B490). It returns the request if `d > Rmin && (d > R \|\| !sub_639650(pos,3))`, the same R as F3. Exceptions: the ship budget (`sub_11A9BC0(settings)`) or human budget (`sub_9E4BB0(settings)+2`) is still unmet, or relocation via `sub_198EFB0`/`sub_198EEE0` succeeds. A request whose spec+0x24 is null is returned at once. |
| **0x02683098** | 0x026830F4 → `sub_F964A0` | `sub_F8F260` | Walks the same +0x4C list for state 4/5. Distance is from `sub_5DABC0` (camera/player, planar mask 0x025DEBD0). The radius is **per spec**: `*(spec+0x24)+0x10` (float). It unspawns if beyond that radius and (`*(spec+0x24)+0x19` != 0, or not visible). |
| 0x0268BB18 | n/a | `sub_101F6F0` → `sub_1018650` | not read |
| 0x1E54A50, 0x26B9920, others | n/a | `sub_5BCD30` | explicit only: the first state-1 request in list +0x34, fed by `sub_79B920` → vt[0x8C] → `sub_5BCA40` [P: npc-spawning.md:25-33] |

- **Into list +0x4C, one way only:** `sub_5BCBE0` (it sets req+0x2C=4 at 0x5BCBF9). Four callers [V]:
  - 0x01982932 `sub_1982900` and 0x01982970 `sub_1982940` (herder client complete): `if req+0x30 && owner->vt[0x4C]()`;
  - 0x00F7EF04 `sub_F7EEE0` and 0x010076B2 `sub_1007690` (other clients complete): `if req+0x30`.
- **It fires once, at build completion.** Then the selector re-tests the request every pass.
  - **Why `PeerShipKeepFar` refused nothing:** it can refuse only at that single completion moment. The per-pass cull is in vt[0x5C], which never calls `sub_5BCBE0` or `sub_79B920`.
  - That the ghost was not yet marked "kept" at completion time: [U]. That fits the build-then-bind order in ships.cpp.
- **Which client a ship request uses.** The herder's requests come from the client keyed by its spec+0x24 settings.
  - Our cloned ship specs reach `sub_F8F260` (0x2683098): crash at 0x00F8F34A [P: polish-2026-12-07.md:151].
  - Herder-owned requests reach `sub_198F080` (0x270B310): crash at 0x198F274 [P: spawn-lib-2026-11-28.md §15].
  - So **both clients hold ship requests** [P]. The exact mapping from spec to client: [U].
- **The spec clone deep-copies +0x24** [V]. `sub_4FECD0` runs `sub_411870(clone+0x24, src+0x24)`, which calls `src->vt[3](0,a3)`; +0x28, +0x34 and +0x38 are copied the same way.
  - So editing `*(clone+0x24)+0x10/+0x19` does **not** touch the engine's source spec. This makes per-clone radius knob K2 safe with respect to sharing.

### F5. Refusal semantics
- Declining at `0x79B8D0` returns 0 **before** any field write. No append, no enqueue [V].
- The request stays at state 1 in spec+0x3C [P: spawnkey.cpp comment].
- The herder keeps retrying each step while its budget is unmet. No owner callback fires. A failed **build** (as opposed to a refused submit) sets req+0x20=9 and runs the engine's own failure path [P: npc-spawning.md:24].
- Herder budgets count only built members (+0x12C/+0x130). A guest that declines every ambient ship therefore has the herder re-request on every update (cost [U]).

### F6. Wanted hunters (NotorietyLogic) [V]
- **Submit.** Undefined code around 0x13CE438:
  - `sub_501D70` new spec, then position params `sub_19C52F0`/`sub_19C5330`;
  - (spec+0x24)+0x14=0;
  - SpawnShipParams 0x98 (`sub_197B9A0`, vt 0x0270A538), template `sub_12FBD20`, `sub_4FEE80(5,params)`;
  - `sub_569560(spec, NL+0x5C, (NL+0x84)->vt[2](0,0), 0, 0)`.
- **Limits.** At most 4 per loop (`[ebp-4]<4`), capped by `sub_1944CD0(*(*(edi+0x10C)+0x1F4))`.
- **On built.** `sub_13CCA00` (owner vt slot 0x026BBE18):
  - sets GcLShip+0x3A1=1 and +0xF8=8;
  - posts NavalOrderEvent (pool `sub_10828B0`) with order +0x34=24 (chase), target +0x88, +0x90=3;
  - calls `sub_64A050(ent,500)`;
  - appends {req,ent} to NL+0xA4;
  - posts NotorietyWantedHunterSpawnedEvent (vt 0x026FCA18, `sub_13BC310`).
- **Unspawn lead.** `sub_13CCEE0` (calls `sub_79B920`; caller `sub_127A1F0`), not read.
- **Not declined today.** The owner vt is 0x026BBE08, not 0x02708E80. With SharedNotoriety both copies spawn hunters, which gives duplicates [U: not observed in a run].

### F7. GameplayCoordinator (missions / scripted / convoy / fort / legendary / boarding crews)
- **Entry.** `sub_FCDB00(GC, spec, lo, hi)` uses owner GC+0x38 and ctx GC+0x1E8 vt[1].
- **57 call sites,** all in GcL statechart states. Sampled:
  - `sub_12B94B0`: 4 items, GC+0x60/+0xC0/+0x120/+0x180;
  - `sub_1079BC0` (naval);
  - `sub_12F6260` (boarding battle);
  - `sub_187DB70` (fort statechart neighbour).
- Which of the 57 sites spawn ships: [U].
- **Identity.** The GC is authored data, not minted, so (GC data id, item index) is a candidate portable key [U].

### F8. Ship type identity
- **Class.** Entity+0x9C: ship ⇔ (f&7)==3 && (f&0x1F8)==0xE8 (`sub_495F80`); class=(f>>9)&0x3F.
  - Enum per `sub_1045CD0`: 1 GunBoat, 2 Schooner, 3 Brig, 4 Frigate, 6 ManOfWar, 7 Jackdaw, 8–11 SuperShip, 12 Qar, 13 Revenge, 14 Begin, 15 Nosso Senhor, 16 Eldorado.
  - The AI type (`sub_1045BC0`) is a separate int [P: ship-class-index.md].
- **Look/faction/crew/cargo.** These come from the template chosen by `SpawnShipParams[0]` (params+0x88/+0x8C handle).
  - The builder takes the first template whose tag is in the selector (+0x3C). Tags come from world state and spawn position. No RNG appears in the read parts.
  - The handle is reset after the build by `sub_469D10` unless params[0x94]&1 [P: ship-spawn-replay-design-2026-11-27.md].
  - The Jackdaw look is a RowSelector of group tags [P: shiplook.h].
- **Full identity** = class + template handle (+ selector tags) + owner kind. **Ship ids are minted, not portable** [P: ship-identity-2026-11-12.md].
- NavalManager (class 0xAC23FDEE, vt 0x02692740, via *0x028B168C) keeps the ship list at +0x3E8 (stride 0xD0, u16 count +0x3EE). Its only increment is 0x109B607 [P: naval-insert-path.md].

### F9. Drive and teleport [V]
- **`SetGlobalMatrixInternal`** `0x528200(m, updatePhysics)`. Data xrefs: 4 vtables (0x1E4A160 = EntityGroup 0x1E4A128 slot 14; 0x1E4CEC8; 0x1E646B8; 0x1E809D8). It:
  - calls `sub_63C2D0`;
  - sets ent+0x50 |= 0x20000;
  - calls `sub_520F80` and `sub_423470`, then vt[0x80](a3);
  - when `updatePhysics` is set, calls `vt[0xBC](comp, ent+0x10)` on every component in [`sub_5269A0`, `sub_526A60`).
- **ShipPhysicComponent** (vt 0x0272D378) slot 47 (0x0272D434) = **`sub_1C80420`**, the ship teleport:
  1. `sub_73F150` (rigid body: when physics state==1 on the body-type-4 path it computes the velocity to the pose via `sub_C982D0`, else `sub_5B4070` sets the transform);
  2. `sub_74F750` on hierarchy +0x24;
  3. if `sub_468830(ent)` (is ship), `sub_74F750` on each sub-body in +0x370 (stride 0x60, u16 count +0x376);
  4. `sub_1C51AD0` (re-caches matrices +0x530..+0x5B0);
  5. vt[0x194](this,0).
- **Conclusion.** `SetGlobalMatrixInternal(m, 1)` is the engine's own whole-ship teleport. It moves the body, the attached hierarchies and the sub-bodies. No separate kinematic API is needed.
- **m_DriveEntity.** Its offset and the ship-update reader that it gates were **not found** in this pass [U]. So "what drive-off skips" is unanswered.
  - One related site: the rigid-body update `sub_74F7A0` tests byte +0x15 (0x74F90F) before a matrix re-solve; mapping that byte to m_DriveEntity is [U].

### F10. MP
- **This pass,** `find string` (case-sensitive substring) over the MP idb:
  - "Naval", "GcLShip", "SpawnShip", "ShipPhysic", "Jackdaw", "Ship", "naval", "Sail", "Cannon", "boat": 0 hits each;
  - "ship": 9 hits, all lowercase words ("ship", "shipping.");
  - "Boat": 3 hits, BoatDrivingEventMonitor, BoatController, BoatFlow;
  - "CrowdHerder": 1 hit, 0x0138568C.
- **Prior pass:** SpawnShipParams, SpawnPlayerShipParams and ShipSpawnedActor are absent from MP. Method: crc32 byte search plus string regex. Control: SP 3/1/1 hits [P: ship-spawn-replay-design-2026-11-27.md].
- **Verdict:** MP carries the CrowdHerder and the generic spawning manager, but no naval classes. There is no naval replication to copy (method in N3).

## Ship-source table

| source | spawn (VA) | owner iface vt | despawn rule | identity across copies | guest refuse point today / should be |
|---|---|---|---|---|---|
| Ambient sea traffic | CrowdHerder `sub_1978B50` (0x1978C95), flush `sub_1954600` | 0x02708E80 | herder cull `sub_19644E0`→`sub_195F160`; client selector `sub_198F080` (Rmin/R at world+0x904 +0x40/+0x44, visibility, budgets); recycle `sub_196FDE0` | minted; class+template only | DetSubmit by **owner vt only** (spawnkey.cpp). Should be owner 0x02708E80 **and** IsShipSpec (params vt 0x0270A538); today it also declines the herder's non-ship members (F3) |
| Wanted hunters | NotorietyLogic, code at 0x13CE438 → `sub_569560` | 0x026BBE08 | lead `sub_13CCEE0` [U] | minted; notoriety-driven | **not refused**. Should be: decline on the guest when SharedNotoriety=1, host streams them |
| Missions / scripted / convoy / fort / legendary / boarding crew | GameplayCoordinator `sub_FCDB00` (57 sites) | 0x026BDE50 | statechart-owned; release `sub_79BA20` | GC data id + item idx [U] | not refused. Should be: decline ship specs from GCs the host owns (mission the host is in), keep the guest's own mission |
| Placed spawners (harbour/docked) [U] | SpawnerComponent `sub_609200` | 0x01E60988 | explicit (`sub_5BCD30` path) [U] | spawner entity is authored data → portable key [U] | not refused |
| Vehicles (rowboats?) [U] | VehicleManager `sub_16845F0`/`sub_1689F20` | 0x026E11F8 | n/a | n/a | not refused |
| Player ship (Jackdaw) | SpawnPlayerShipParams (ctor callers sub_11EA2A0 / sub_11F7CB0 / sub_11F7CE0) [P] | n/a | n/a | class 7, one per copy | never refuse (class 7 is local) |
| Boarding outcome | release `sub_122DF00`→`sub_79BA20`; crippled far sink `sub_1205280` at 1000 m (0x01205379) [P] | inherits | sink / release | follows the source ship | mirror host outcome |
| Fleet | FleetManager 0x02717300: menu-only [U] | n/a | n/a | n/a | n/a |
| Wrecks | not found [UNPROVEN] | n/a | n/a | n/a | n/a |

## 1:1 recipe
1. **Guest decline by ship spec, not by owner.**
   - In DetSubmit (`0x79B8D0`), refuse when IsShipSpec(req+0x10) (params vt 0x0270A538) and the owner vt ∈ {0x02708E80, 0x026BBE08 when SharedNotoriety, 0x026BDE50 for GCs the host drives}.
   - Never refuse class 7 or our own requests.
   - Non-ship herder members pass, which fixes the over-decline in F3.
2. **Host streams the type.** Per ship, send:
   - class ((f>>9)&0x3F);
   - the template handle (params+0x88/+0x8C, read at submit before `sub_469D10` resets it);
   - the selector tags;
   - owner kind;
   - pose.
3. **Guest builds** with a spec clone (`sub_4FECD0`, deep copy of +0x24) with the template forced (params[0x94]|=1 so the handle survives), submitted under the private owner as today.
4. **Keep alive. Pick one:**
   - **K1:** swap vt[0x5C] (0x0270B36C herder client, 0x026830F4 client 0x2683098) for a wrapper that hides our kept requests from the selector.
   - **K2:** for our clones, set `*(clone+0x24)+0x10` = 1e9 and `+0x19` = 0. This works only on the 0x2683098 path (F4: the clone does not share +0x24).
   - **K3:** submit our ghosts with req+0x30 = 0, so `sub_5BCBE0` never puts them on +0x4C and no selector ever sees them. That conflicts with the crash-H fix (release needed for fast travel) [U].
   - **Prefer K1.** It is the only knob that covers both selectors and leaves engine specs alone.
5. **Drive** with `SetGlobalMatrixInternal(m, 1)` (0x528200). Physics slot 47 `sub_1C80420` moves the body, the hierarchies and the sub-bodies.
6. **Unspawn.** When the host stream ends, call `sub_79B920(req,4)`; the drain removes the hull. Boarded or captured ships follow the host's `sub_79BA20` release.

## Negatives (METHOD / COVERED / NAMES)
- **N1: the cull is not routed through `sub_5BCBE0` or `sub_79B920`.**
  - METHOD: decompiled `sub_5B2000`, `sub_1991F70`→`sub_198F080`, `sub_F964A0`→`sub_F8F260`, `sub_5BF290`; read callers of `sub_5BCBE0` (4, F4).
  - COVERED: client vtables 0x270B310 and 0x2683098 (SP).
  - NAMES: `sub_198F080`, `sub_F8F260`.
  - NOT COVERED: `sub_1018650` (0x268BB18). Verdict for the two read clients: NEGATIVE.
- **N2: writers of req+0x2C=4.**
  - METHOD: text search for `mov dword ptr [e??+2Ch], 4`.
  - COVERED: SP 0x400000–0x900000. Hits: 0x5BCBF9, 0x79DA6A, 0x8BDBD9 (no function, unexamined).
  - NAMES: n/a.
  - SKIPPED: other ranges, register-source and `lea`+indirect families. → **UNPROVEN** as "only".
- **N3: MP has no naval classes.**
  - METHOD: string search, as in F10.
  - COVERED: the whole MP string cache (80,077 strings), plus the prior crc32 byte search.
  - NAMES: Naval, GcLShip, SpawnShip, ShipPhysic, Jackdaw, Ship, Sail, Cannon; crc of SpawnShipParams, SpawnPlayerShipParams, ShipSpawnedActor.
  - Control: CrowdHerder hit and SP hits. → NEGATIVE (MP).
- **N4: wrecks spawner.** METHOD: none run this pass. → **UNPROVEN.**
- **N5: m_DriveEntity reader.**
  - METHOD: byte +0x15 search over 0x730000–0x760000 and 0x1C40000–0x1CB0000.
  - COVERED: those two bands (10 hits, 2 read).
  - NAMES: n/a. → **UNPROVEN**; the offset is still unknown.

### F8. Ship despawn rules read 2026-12-15 [V, SP]
- **Client 0x0268BB18, slot 23** (`sub_101F6F0` -> `sub_1018650`, then the base `sub_5BCD30`). Slot 23 is the client's
  "next request to process". The base returns the first request on the despawn list (+0x34, count u16 +0x3A) in state 1.
  This client first looks for a **request to evict**:
  - It walks its requests (+0x4C, count u16 +0x52) in state 4 or 5 that have a body (req+0x34).
  - Reference point: `sub_5DABC0` on `(client+0x20)->+0x808`. That is a per-frame cached position: an entity's
    position when the object holds a handle at +0x5C/+0x60, else its +0x80 vector. Which entity this is (player, camera,
    focus) is not read [U].
  - Distance: **planar** (mask `xmmword_1E3F9A0` keeps x and y only), squared, against `(spec position params)+0x24`
    squared (`sub_4EFD00(spec)+36`). So the radius is **per spec**, from data.
  - Beyond the radius, the request is evicted when the params byte +0x28 is set, or when the body is **off screen**
    (`sub_639650(pos,3)` -> `sub_638530(dword_2ABE514+0xB0, pos)` false).
  - Otherwise it falls back to the base.
  So this client despawns its ships by distance plus off-screen, with the radius in the spawn data. This is the SP rule
  behind the measured 973-997 m at sea [P] (the per-spec value is not read; consistent, not proven).
- **Hunter unspawn** `sub_13CCEE0(NL, handle)` (caller `sub_127A1F0`):
  - It runs only when `sub_11DDED0(entity)` is false.
  - It finds the hunter record in NL+0x100 (count u16 +0x106) by entity.
  - When `sub_139CD80(record)` and the player's ship test pass (`sub_FB3220(handle)+0x5D0`), it posts sound/music cue
    579-582 by record+8 (1-4).
  - Then it unspawns with mode 4.
  - It is not a distance rule. What `sub_11DDED0` tests is not read [U].
- Negative scope: METHOD decompile of the two functions, slot 23 of the base client and this client (SP). COVERED: those.
  NAMES: none. Not covered: the other 4 clients' slot 23 overrides (`sub_F964A0`, `sub_1991F70` and the data slots
  `0x026A94AC`, `0x026B997C`, `0x027194B4`, `0x02725E04` point at the base or wrappers, not read), and MP.

### F9. Which code builds ship spawns (2026-12-15) [V, SP]
- SpawnShipParams (0x98 bytes, vt `0x0270A538`) is built by its ctor `sub_197B9A0` at 6 sites:
  - `sub_11EA2A0` and `sub_11F7CB0`: small wrappers, callers not read.
  - `0x13CE3EE`: no function; the wanted hunters, F6.
  - `sub_1439100`: not read.
  - `sub_156EAE0`: below.
  - `0x1826FE0`: no function, not read.
  The vtable is also referenced by `sub_197B9C0`, `sub_1982A50` and `0x1982A3E`. The ctor family alone is incomplete,
  because a clone keeps the vtable without calling the ctor.
- Of the 57 `sub_FCDB00` (GameplayCoordinator submit) sites, **only `sub_156EAE0` builds ship params itself.** The other
  56 submit specs that already exist (from data). Whether they are ships is decided by the spec's params class in the data,
  so a static intersection cannot sort them. Runtime-only: log the params vtable at `sub_FCDB00` entry.
- `sub_156EAE0` is a GC statechart state that spawns a group of ships:
  - It reads a list from `sub_15F3DE0(entity, byte cfg+0xB4)` and the matching rows with `sub_15EB6F0` / `sub_15EB7B0`.
  - For each row it builds a new SpawningSpecification of type 3 with the row's matrix (+0x10 position, +0x20 rotation),
    flag `spec+0x38 |= 1`, SpawnShipParams with template `sub_12FBD20(row+0xC)` and `sub_4FEE80(5, params)`.
  - It submits through `sub_FCDB00(GC+0x70, spec, 0, 0)`.
  - It also draws a random delay between two floats of the group object (+0x348 .. +0x34C, the engine LCG
    `dword_4DD992C`).
  - With no group, it transitions on `dword_2AC1E10`.
  - Which content this is (convoy, fleet, legendary) is not named [U].
- Co-op meaning: this state uses the engine's random stream, so two copies can draw different delays. It is a candidate
  for host-only spawning (the guest declines by spec) like the herder.

## UNVERIFIED
- The runtime values of world+0x904 +0x40/+0x44 at sea (expected ≈1000 from the measured 973–997 m).
- Which client a given ship spec maps to (the +0x24 registry key).
- That the decline today suppresses the herder's land crowd on the guest.
- Duplicate hunters under SharedNotoriety.
- Which of the 57 GC sites spawn ships; GC portable key.
- SpawnerComponent = harbour/docked ships; VehicleManager = rowboats.
- Fleet menu-only.
- K1/K2/K3 effect.
- m_DriveEntity offset and what drive-off skips.
- Whether the herder's retry while declined costs measurable frame time.

## Next
1. Done 2026-12-15 (F8). Reference object read (F8, World+0x808 focus). Next: one live read of focus +0x5C/+0x60 on both copies; the per-spec radius values (data).
2. Find the m_DriveEntity offset: CharacterController/PhysicComponent ctor, then field readers in the ShipPhysicComponent update (vt 0x0272D378 slots).
3. Log the client vt for each ship request on one live run (owner vt, client vt, class). This is the only runtime-only fact here. PASS = every class 1–6 request maps to exactly one client.
4. Done statically as far as it goes (F9): 1 of 57 builds ship params; the other 56 need a runtime log of the params vt at `sub_FCDB00`.
5. Implement recipe step 1 (decline by spec) before K1; the over-decline fix is independent of keep-alive.

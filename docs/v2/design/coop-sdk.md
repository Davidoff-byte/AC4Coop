# The co-op SDK (v2/sdk)

2026-12-14, branch `feat/coop-sdk`. krys: "a full sdk to really build the coop on it".

## What it is

One API between the co-op features (`v2/sync`, 71 files) and the engine (`v2/engine`). Before this branch the sync
layer included 40 different engine headers directly and the movement and object SDKs lived on their own branches. Now:

- the movement SDK (`feat/movement-sdk` 5070036) and the object SDK (`feat/object-spawn` ebfb9e7) are merged into the
  co-op mod (they were not on `rewrite/v2`);
- every sync file reaches the engine only through `v2/sdk/*.h` (0 engine includes left in `v2/sync`, 0 allowlist
  entries);
- `tools/sdk_layer_gate.py` keeps it that way (pre-commit, next to the spine gate).

| Header | Namespace | What a co-op feature does with it | Engine module(s) |
|---|---|---|---|
| world.h | `sdk::world` | current world, local player, ground probe, pause / frame counters | world |
| entity.h | `sdk::entity` | identity and liveness of any body (`HandleOf`, `StillIs`, `Alive`, `Ref::Valid`), position, facing, Human | npc |
| spawn.h | `sdk::spawn` | NPC replicas, AI ships, Jackdaws from the engine's own spawner specs; look capture | spawnlib |
| | `sdk::spawn::keys` | the spawn key (the cross-machine id of a spawned body) | spawnkey |
| | `sdk::spawn::object` | any other world object: instantiate a template, place, add / remove | objsdk |
| puppet.h | `sdk::puppet` | the partner's body: build with its look, weapons, add / remove, copy drive | puppet |
| ai.h | `sdk::ai` | find NPCs, take / release, health, kill, die, dead context, action hold | npc, deadctx |
| drive.h | `sdk::drive` | matrix, action alias / ratio / freeze | npc |
| | `sdk::drive::nav` | the engine's own locomotion (CSrvNavigation, IHumanGround) | movesdk |
| avatar.h | `sdk::avatar` | the local player's pose / animation capture, action controllers | avatar |
| math.h | `sdk::math` | transforms, quaternions (pure) | HookMath |
| naval.h | `sdk::naval::{ship,rules,state,fire,look,pvp,fort}` | ships and the sea | ship, naval, shipstate, shipfire, shiplook, pvp, fort |
| combat.h | `sdk::combat::{fight,stim,sense,hitfx,assassin,darts,smoke,coord,coordgate,scguard}` | fights and the AI around them | same names |
| player.h | `sdk::player::{gear,items,buildlock,save,rewards,notoriety,collect,mission,travel,mapicon,faction}` | the player's game state | gear, itemtable, buildlock, savegame, ... |
| crowd.h | `sdk::crowd::{keep,load}` | civilians: herder keep, load radius | crowdkeep, crowdload |
| env.h | `sdk::env::weather` | weather, time of day | weather |

The first nine are **curated**: every name is listed by what it is for. naval / combat / player / crowd / env expose each
engine module as a sub-namespace (`sdk::naval::ship` is `engine::ship`) until they are curated the same way; the sync
code already names them through the SDK, so curating them later touches only `v2/sdk`.

Thread contracts, receipts and measured runs stay where they are, on each engine function (the SDK headers point there).

## Proof that moving onto it changed nothing

Every SDK name is the engine function itself (a C++ using-declaration), so the move is pure renaming. Oracle:
`tools/text_identity.py`, two modes.

- Whole `.text`: slice 1 (24 files) - `.text` 1,016,210 B byte-identical to the base build (3892da9), sha256
  3c51315bdb94b900. Control: two clean builds of the base are identical (the build is `/Brepro` + LTCG).
- Per function (`--map`, linker maps from `LINK=/MAP:<file>`): slice 2 (the other 30 files) made the linker place two
  small functions in another order, so whole-`.text` FAILs on call displacements only. Per function, with relocated
  pointers and rel32 call targets read as symbols: 3137 / 3137 functions, 0 different - PASS. Negative control: a real
  wrapper (`sdk::entity::SetHidden` used in owned.cpp instead of the raw cast) FAILs (CivTick and two `$LN` blocks
  differ, inlining changed), so that change was not kept; the helper stays in `entity.h` for new code.
- Limit of the per-function mode: a pointer token matches when either the symbol holding the address or the one holding
  address - 1 is the same on both sides (an array's end pointer). Two different strings at the same place after the
  same symbol would compare equal. Build strings (`BUILD_GIT_*` in DllMain) are such a case and are not judged.
- Build of both slices: compiles with no errors; unit tests and gates below.

## Rules for new co-op code

1. A sync file includes `../sdk/<domain>.h`, never `../engine/...`, and names `sdk::...`, never `engine::...`
   (`tools/sdk_layer_gate.py` L1 / L2; `--selftest` plants each violation and checks it is caught).
2. Missing engine capability: add it to the engine module first (RE, receipt in `decomp/units.json`, spine gate), then
   export it from the SDK header of its domain.
3. A body held across frames is an `sdk::entity::Ref` (pointer + handle); call `Valid()` before any engine call on it.
4. A pure move onto the SDK is proven with `tools/text_identity.py`; a change that is not identical is a behaviour change
   and needs its own test.

## Verification status by domain (recorded evidence, not re-run on this branch)

| Domain | Status | Where recorded |
|---|---|---|
| spawn (NPC replicas) | live: 27/27 follow builds, 31-32 ms each (v1 run T8) | engine/spawnlib.h header |
| spawn (ships) | live: T8 7/7, T15 at sea; late-restore jumps 4/4 -> 0/4 | engine/spawnlib.h header |
| spawn::keys | live: static points equal on two copies 68/69, 12/12 guards bound at 0.0 m | engine/spawnkey.h header |
| spawn::object | live: gate PASS, 8/8 spawns PASS incl. 6 placed-object clones | commit ebfb9e7, docs/v2/re/object-spawning.md |
| drive::nav | gate live PASS; NavReplica as the visual drive REJECTED (alias match 34.9 % on foot) | docs/v2/evidence/movesdk-gate-2026-12-13.md, navrep-run1 |
| puppet copy drive | S-anim run 1 identity 98.1 / 94.5 % (FAIL one way; PuppetRetarget added); ledge desync open | docs/v2/evidence/sanim-run1-2026-12-14.md |
| everything | AC4BFSP.exe 1.08 only. No SDK entry is checked against AC4BFMP.exe | BuildGate |

## Open

- The movement SDK is still worked on in its own thread (ledge desync, S-anim). Its later commits merge into this branch
  the same way (`git merge feat/movement-sdk`); the sync side already calls it through `sdk::drive::nav` / `sdk::puppet`.
- Curate naval / combat / player (largest: `sdk::naval::ship`, 206 call sites).
- One spawn completion stream (NPC, ship, Jackdaw, object, puppet) instead of one Take function per kind: new behaviour,
  needs its own test; not started.
- v2/core and v2/dev still include engine headers directly (they are not the sync layer; not gated).

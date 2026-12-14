# AC4Coop SDK

A C++ API for native plugins in **Assassin's Creed IV Black Flag** (PC, `AC4BFSP.exe` 1.08). It covers spawning (NPCs,
ships, the Jackdaw, any placed world object), the NPC AI, moving and animating bodies, the remote player's puppet,
entity lifetime and the rest of the game state a co-op mod has to touch. The AC4Coop co-op mod is built on it: all 71
sync files under `v2/sync` reach the engine only through these headers, and a gate keeps it that way.

- **Every name:** [API.md](API.md) (621 names, generated from the headers by `tools/sdk_doc.py`).
- **Design and proofs:** [../design/coop-sdk.md](../design/coop-sdk.md).
- **Reverse-engineering notes behind it:** `docs/v2/re/` (spawner-system, object-spawning, movement-stack,
  entity-component-tick, npc-spawning).

Status, 2026-12-14: branch `feat/coop-sdk`. What has and has not been checked in the game is listed under
[Verified](#verified-and-not-verified). The binary is `AC4BFSP.exe` 1.08 only. No entry has been checked against
`AC4BFMP.exe`.

## Quick start

```cpp
#include "sdk/sdk.h"            // or just the domain you need: sdk/spawn.h, sdk/ai.h, ...
using namespace v2::sdk;

void MyTick(void*, uint64_t nowUs) {                  // registered with tick::Register: runs on the game tick
    void* me = world::LocalPlayerEntity();
    float p[3];
    if (!me || !entity::Position(me, p)) return;

    static ai::Guard g[32];
    const float c[1][3] = { { p[0], p[1], p[2] } };
    int n = ai::Scan(c, 1, 25.0f, true, g, 32);       // fighters within 25 m
    // ... every finished spawn of any kind, in order, without taking it from anyone else:
    static uint32_t cursor = 0;
    spawn::Done d[16];
    for (int i = 0, k = spawn::ReadDone(&cursor, d, 16); i < k; ++i) { /* d[i].made, d[i].ent ... */ }
}
```

Build: Visual Studio 2022+ toolset v143, Win32. `v2/AC4Coop2.vcxproj` (Release or DevTools); tests are in
`v2/tests/AC4Coop2Tests.vcxproj`. The output is an `.asi` for an ASI loader.

## Writing a plugin

A plugin is one `.cpp` file. It registers itself, so nothing else in the mod changes:

```cpp
#include "../sdk.h"
#include "../plugin.h"
#include "../../core/tick.h"
using namespace v2::sdk;

static void MyTick(void*, uint64_t nowUs) {
    const entity::Ref me = entity::Ref::Of(world::LocalPlayerEntity());
    float p[3];
    if (!me.Valid() || !entity::Position(me.ent, p)) return;   // Valid() before every engine call on a held body
    // ...
}

AC4COOP_PLUGIN(my_plugin) { v2::tick::Register("my-plugin", 980, &MyTick); }
```

1. Copy `v2/sdk/plugins/hello_plugin.cpp`, rename the id, and add the file to `v2/AC4Coop2.vcxproj`.
2. The `AC4COOP_PLUGIN` body runs once at start-up, on the init thread, after the co-op modules and before the game
   tick starts. Register ticks and own-updates there, and read `Cfg()`. The log gets a `[Plugin] <id>` line per plugin.
3. Plugins start in link order. Never depend on another plugin's init.
4. Keep a plugin off by default when it changes the game: gate it on an ini key, as the hello plugin does with
   `[Dev] SdkExamples` bit 8.

The hello plugin logs the player's position, the class the player's body runs as, and how many spawns finished, every
10 s (`[Hello]`). It builds in every configuration.

## Domains

| Header | Namespace | For |
|---|---|---|
| `world.h` | `sdk::world` | the current world, the local player, ground probe, pause and frame counters |
| `entity.h` | `sdk::entity` | who a body is and whether it is still there: handle, `StillIs`, `Alive`, position, facing, `Ref` |
| `spawn.h` | `sdk::spawn` | NPC replicas, AI ships and Jackdaws built from the engine's own spawner specs; the look capture |
| | `sdk::spawn::keys` | the spawn key: an id for a spawned body that two copies of the game compute the same way |
| | `sdk::spawn::object` | any other world object: instantiate a template or clone a placed object, place, add, remove, list the world |
| `spawnfeed.h` | `sdk::spawn` | one ordered stream of every finished spawn, any number of readers |
| `plugin.h` | `sdk::plugin` | drop-in plugins: one `.cpp` with `AC4COOP_PLUGIN(id) { ... }` registers itself ([Writing a plugin](#writing-a-plugin)) |
| `coop.h` | `sdk::coop` | co-op classes: a body becomes a `CoopHuman` / `CoopAnimal`, an engine class of its own whose update the engine calls ([../re/coop-classes.md](../re/coop-classes.md)) |
| `puppet.h` | `sdk::puppet` | the remote player's body: build with its look and weapons, add and remove, the copy drive |
| `ai.h` | `sdk::ai` | find NPCs, take and release them, health, kills, death and the Dead AI context, action hold |
| `drive.h` | `sdk::drive` | write a body's matrix, play an action alias, set the ratio, freeze |
| | `sdk::drive::nav` | the engine's own locomotion: `CSrvNavigation` for any Human, `IHumanGround` intent for the local player |
| `avatar.h` | `sdk::avatar` | the local player's pose and animation capture, action controllers |
| `math.h` | `sdk::math` | transforms and quaternions (pure code) |
| `naval.h` | `sdk::naval::*` | ships, hulls, damage stages, broadsides, Jackdaw look, ship PvP, forts |
| `combat.h` | `sdk::combat::*` | fight hits, stimuli and sight, hit FX, assassinations, darts, smoke, fight coordinators |
| `player.h` | `sdk::player::*` | gear, items, saves, rewards, notoriety, collectibles, missions, fast travel, map icons, factions |
| `crowd.h` | `sdk::crowd::*` | civilians: the herder keep and the crowd load radius |
| `env.h` | `sdk::env::weather` | weather and time of day |

The first ten are written by hand and grouped by purpose. `naval`, `combat`, `player`, `crowd` and `env` are generated
by `tools/sdk_curate.py`, which gives one sub-namespace per engine module with every public name listed.

Each SDK name is the engine module's own function, re-exported with a `using` declaration. The thread rule, the
addresses it calls and the run that measured it are written on the declaration in `v2/engine/<module>.h`, and
[API.md](API.md) copies those notes next to each name.

## Co-op classes

This is Kamzik's "custom co-op classes instead of hooking" step, for the bodies co-op drives. A body becomes a
`CoopHuman` (or `CoopAnimal`): an engine class derived from Human (AnimalActor) the way the engine's own classes derive,
with a vtable that is the base's except for the per-frame update. `sdk::coop::Adopt(body)` swaps that one body's vtable
pointer. From then on the engine itself calls the class's update for it, which runs the engine's update and then the
body's co-op work. Nothing in the game's code or shared tables is patched for it, and every other body is untouched.
The partner's puppet, guard copies, owned NPCs and animals are adopted where they are bound. Turn it on with
`[Coop] CoopClasses=1`. A body leaves its class when it leaves co-op's table (`sdk::coop::Release`), not when the AI
takes it back: a handed-back body is still followed. In the game (2026-12-14, two copies on one PC, about 3 minutes,
by hand): the gate passed on both copies, each copy adopted 43 bodies and ran about 2,570 class updates a second, and
neither crashed. The update-rate, animation and hand-back checks (C3-C5) have not been judged yet. The local player's
tick and the event hooks still use hooks; replacing them is next. See [../re/coop-classes.md](../re/coop-classes.md).

## Rules

Off by default, so nothing here changes the game until it is switched on: `[Coop] CoopClasses`, `CivilianRelay`
(civilians near the guest driven from the host's) and `AnimalRelay` (the same for animals, not checked in the game) are
all `0` in the shipped `AC4Coop.ini`.

1. **Thread.** Engine calls run on the game tick (`tick::Register`) or on the body's own update, unless the
   declaration says another thread is safe. There is no SEH around engine calls, and engine memory is read through
   `mem::Read`.
2. **Lifetime.** The engine frees bodies without notice: far deactivation, world unload, a sunk ship's teardown, and a
   freed address is soon another body. Hold a body as `entity::Ref::Of(ent)` (pointer plus its own handle,
   `entity::HandleOf`) and call `Valid()` before every engine call on it. `entity::Alive(ent)` alone is not enough: it
   reads whatever body sits at that address now.
   - A spawn-feed record carries `gen` (`tick::WorldGen()` when it was noted) and `handle` (`HandleOf(ent)` then). Hold
     it as `entity::Ref{ (void*)d.ent, d.handle }`, and skip it when `d.gen != tick::WorldGen()`.
   - NPC, ship and Jackdaw records are noted when the build is taken. A build of an older world is dropped before that
     (`spawn::GetStale()` counts them), so these records are always bodies of the world they name.
   - Puppet and object records are noted when the add is requested. The engine adds the entity on the next frame, so the
     handle can still be 0 (then `Valid()` is false): read the record again a frame later through `HandleOf(ent)`.
   - A new reader starts with its cursor at 0 and gets every record still held, with nothing reported lost.
3. **Gates.** Signature-checked subsystems (`drive::nav`, `spawn::object`) refuse every call when their gate failed at
   start-up (`Ready()` is false, and nav returns `kNotReady`). Check before use.
4. **Layering.** Co-op code includes `sdk/...` and never `engine/...`. `tools/sdk_layer_gate.py` fails the commit
   otherwise. Anything new goes into an engine module first, with its receipt in `decomp/units.json` and the spine
   gate, and is then exported from its SDK header.

## Examples (DevTools build, off by default)

`v2/sdk/examples/` holds small, complete plugins written only against the SDK. Turn them on in `AC4Coop.ini`:

```ini
[Dev]
SdkExamples=7      ; bitmask: 1 spawn feed, 2 guards, 4 F7 barrel clone
SdkCensusSec=20    ; world census every 20 s (10 files at most)
```

| Bit | Example | What it shows |
|---|---|---|
| 1 | **feed** (`examples.cpp`, `FeedTick`) | A reader with its own cursor on `spawn::ReadDone`. It logs every finished spawn (`[SdkEx] feed #seq Npc/Ship/Jackdaw/Puppet/Object`), checks the world generation and the record's `entity::Ref` before reading a position, and reports lost records. |
| 2 | **guards** (`GuardsTick`) | Read-only AI. Every 5 s it runs `ai::Scan` at 30 m around the player and logs life, fight archetype, `entity::FighterType`, stage and `ai::AwarenessOf`. |
| 4 | **object** (`ObjectTick`) | Spawning an object. On F7 (only when the game window has focus) it finds the nearest entity whose description contains `BarrelSound` within 40 m (`spawn::object::WorldEntityList`, `DescribeEntity`) and clones it 3 m in front of the player with `spawn::object::Spawn`. The clone then appears in the feed. |
| - | **census** (`census.cpp`, `SdkCensusSec`) | Writes every entity of the world (description, position, spawn key and kind, archetype) to `spawn_census_<pid>_<n>.tsv` in the log folder. |

**Census.** Put two copies of the game at the same spot, then run:

```
py -3.14 tools/census_match.py spawn_census_A_3.tsv spawn_census_B_3.tsv --radius 120
```

For each kind of entity it reports how many match on the other copy, first by spawn key and otherwise within 1 m:

- `SAME` means each copy builds the same entity itself, so it can be bound natively.
- `DIFFERS` means the copies roll it differently, so the owner's copy has to be replayed.
- `ONE-SIDE` means streaming range or story state.

This is the measurement behind a "spawn the world from the host?" decision. The answer comes per type, not as one
switch. `--selftest` checks the matcher.

There is no "drive a puppet" example. The puppet drive is the co-op mod itself (`sdk::puppet::Drive`, used in
`v2/sync/puppet*.cpp`), and a standalone sample would need a second game copy to have anything to drive.
`sdk::drive::nav::NavigateTo` is documented in API.md. Its live record is below.

## Verified and not verified

What was run in the game is recorded per domain. Nothing new was run in the game for this branch: the merge and the
move onto the SDK were proven by build identity (below), not by play.

| Domain | In game | Record |
|---|---|---|
| `spawn` NPC replicas | yes: 27 / 27 follow builds, 31-32 ms each | `v2/engine/spawnlib.h` |
| `spawn` ships | yes: 7 / 7, and at sea; late-restore jumps 4 / 4 -> 0 / 4 | `v2/engine/spawnlib.h` |
| `spawn::keys` | yes: static points equal on two copies 68 / 69, 12 / 12 guards bound at 0.0 m | `v2/engine/spawnkey.h` |
| `spawn::object` | yes: gate PASS, 8 / 8 spawns incl. 6 placed-object clones | `docs/v2/re/object-spawning.md` |
| placed objects stream through the NPC spawner pipeline | yes (QueueAdd <- 0x00423007 <- sub_5C5770) | `docs/v2/re/object-spawning.md` |
| `drive::nav` | signature gate PASS; as the visual drive of a remote body, rejected (34.9 % animation match on foot) | `docs/v2/evidence/movesdk-gate-2026-12-13.md` |
| puppet copy drive | yes: animation identity 98.1 % / 94.5 % (one direction under the 98 % bar); ledge desync open | `docs/v2/evidence/sanim-run1-2026-12-14.md` |
| `ai` Dead context (`ReplicaDieContext`) | **no**: static only | `docs/v2/evidence/dead-guards-2026-12-13.md` |
| co-op classes (`sdk::coop`) | partly: C1 gate and C2 adoption pass on two copies (43 bodies each, no crash in ~3 min); C3-C5 not judged | `docs/v2/re/coop-classes.md` |
| drop-in plugins (`sdk::plugin`) | **no**: unit tests (2); the hello plugin builds in both configurations | `tests/test_plugin.cpp` |
| spawn feed | **no**: unit tests (4, a mutation check fails them) | `tests/test_spawnfeed.cpp` |
| examples and census | **no**: they build (DevTools) and the matcher's selftest passes | `v2/sdk/examples/`, `tools/census_match.py` |
| move of `v2/sync` onto the SDK | identical machine code: whole `.text` for 24 files, 3137 / 3137 functions for the other 30 | `../design/coop-sdk.md` |
| `AC4BFMP.exe` (multiplayer exe) | **not covered** by any entry | - |

The gates run before every commit: `tools/v2_ini_check.py`, `tools/spine_gate.py`, `tools/verify_signatures.py`,
`tools/movesdk_sigs_check.py`, `tools/objsdk_sigs_check.py`, `tools/sdk_layer_gate.py`, `tools/sdk_curate.py --check`
and `tools/sdk_doc.py --check`, plus 167 unit tests. `tools/coopclass_sigs_check.py`, `movesdk_sigs_check.py` and `objsdk_sigs_check.py` check the
signature gates offline against the reference exe.

## Credits

- **Kamzik123.** Several parts build on his research and code. Each one was checked in IDA against `AC4BFSP.exe` 1.08
  before use.
  - The AI-context entry points `AIActor::EnterContext` 0x0052DFF0, `ExitCurrentContext` 0x0052C330 and
    `GetCurrentContextID` 0x0052C2E0 come from [AC4BFCommunityPatches](https://github.com/Kamzik123/AC4BFCommunityPatches)
    and are used with permission. They are behind `sdk::ai`'s dead context (`engine/deadctx.h`, `engine/npc.cpp`).
  - The custom-class route (`CustomClasses.cpp`, `ClassManager::AddClass`) guided the entity and component study in
    `docs/v2/re/entity-component-tick.md` §2.
  - His advice to drive co-op bodies through the engine's own movement, rather than hooks or matrix writes, started the
    movement SDK (`sdk::drive::nav`, `docs/v2/design/nav-replica.md`).
  - His advice to add custom co-op classes instead of hooking existing code is what `sdk::coop` builds (`CoopHuman`,
    `CoopAnimal`; `docs/v2/re/coop-classes.md`).
  - The co-op repository began from his AC4Coop skeleton, which has since been fully rewritten (see `CREDITS.md`).
- Everything else, including the RE, the engine modules, the sync layer and the gates, is Davidoff-byte's work on this
  project.

# Shared notoriety (wanted level) — design and RE map

`[Coop] SharedNotoriety` (default 0). Code: `v2/sync/notoriety.{h,cpp}`, `v2/engine/notoriety.{h,cpp}`.
Oracle: `tools/scenarios/S-notoriety.ps1` + `tools/notoriety_judge.py`. Evidence: `docs/v2/evidence/integration-2026-12-05.md` (S-notoriety arm 1 PASS, arm 0 control PASS).

## 1. Static map (IDA 9.3, `AC4BFSP.exe`, imagebase 0x400000, 2026-12-01)

Method: idalib on a copy of `D:\AC4-RE\ida\AC4BFSP.exe.i64` (saved 2026-12-01 04:56; the shared copy was open in
another session and the `ida` MCP server did not connect). Decompile + disassembly + `XrefsTo` on the copy. SP only:
**`AC4BFMP.exe` was not opened** for this map, so nothing below is a claim about MP.

### 1.1 Objects

| what | where | read |
|---|---|---|
| manager | global `dword_4DECBE0`; ctor `sub_127B0E0` (vtable `0x026A6B60`) | 101 code xrefs to the global, 66 functions |
| NotorietyLogic (class map: `NotorietyLogic`, size 0x160) | `*(mgr+0x0C)` | one block per type |
| naval block (type 1) | logic +188 | +0 level, +4 previous level, +8 points, +12 points rate (float), +16/+20/+24 this / next / previous level descriptor (`sub_138FA10`) |
| land block (any other type; 0) | logic +216 | same layout (+216 level, +224 points, +228 rate) |
| level descriptor | `sub_124C6B0(settings, type, level)`, settings = logic +268 (arrays at +16 naval, +24 land) | +4 = points to the next level (`sub_13CC960`); +8 list = on-change effects, +16 list = enter effects (each `vtable+88`, `sub_162C700`) |
| mgr+377 | lock byte: the setter's 3rd arg writes it; every natural change refuses while set | `sub_126FAC0`, `sub_1271A30` |
| mgr+571 | system on (`MissionActionEnableNotorietySystem`); points go through `sub_13CEB80` only when set | `sub_126FAC0`, `sub_126F910` |
| mgr+572 | active / shown (HUD reads, `Info.enabled`); clearing it while +571 is set saves and turns +571 off | `sub_126F910` |
| mgr+580 | forced-notoriety scope counter: event `sub_126FB60` type 0 saves both levels (`sub_12645A0`), ++, raises land to >= 2; type 1 --, restores at 0 (`sub_1264630`) | |
| mgr+504 | the manager's event bus: `sub_1266870` events, posted by `sub_649FE0` (type 0 = level change {+12 level, +16 previous, +20 type, +24 lock}, type 1 = points / lock change) | 16 functions reference mgr+504 (subscribe `sub_777350`, unsubscribe `sub_777360`, post); their handlers not opened |

### 1.2 Writers (how a level is raised and cleared)

| route | function | call |
|---|---|---|
| setter | `sub_126FAC0` thiscall(mgr; level, points, lock, type, fx, release), `retn 18h` | level -> `sub_13CA0D0(level, type, fx, release)` -> `sub_13C9FE0(level, type, fx)` (previous = level, `sub_138FA10` new level + descriptors, `sub_13C3B90` posts the type-0 event and, if fx and the level changed, runs the on-change list; then, if fx, the enter list); naval level 0 with release: each entry of the list at logic +256 gets `sub_79B920(4)` (the spawning request's unspawn, see `PeerShipKeepFar`; that these are the naval hunters: UNVERIFIED); points -> `sub_13CEB80` (mgr+571) else `sub_138FAA0` |
| points | `sub_13CEB80` thiscall(logic; points, type), `retn 8` | points < 0 at level 0 -> 0; writes, posts a type-1 event, `sub_13CC960` steps the level up (points >= threshold) or down (points < 0) via `sub_13C9FE0` with fx 1 |
| crimes (land) | `sub_1276C30`, `sub_1276D00`, `sub_1276E70` (periodic, mgr+592..604 timer), `sub_1276A10` (generic, type arg) | `points + amount * rate` -> `sub_13CEB80`, each gated like the validator |
| naval crime | `sub_127A120` | naval points + amount * rate -> `sub_13CEB80` (validator conditions inline) |
| lowering commands | `sub_1276F20(cmd)`: mode 0 points -= byte8 (validator first), mode 1 level -= byte9 (to 0 when >= level: `sub_13CA0D0(0, type, 1, 1)` + points 0), mode 2 clear | callers: `sub_191CEA0` (cmd mgr+208 / +256 / +220: three bribe kinds, sounds 329-331), `sub_17AF5F0` (mgr+232, a poster: sound 312), `sub_19694C0` (mgr+244 when a counter mgr+76 reaches mgr+60), `sub_127D9A0` (mgr+296, naval, a paid choice), `sub_12F6820` (mgr+356), `sub_17BFD10`, `sub_17BFF50` |
| direct sets | `sub_1095AB0` naval clear (0,0,0,1,0,0); `sub_169DEE0` naval 4 (4, saved points, 0, 1, 1, 1); `sub_126FB60` land 2 (2,0,0,0,1,1); `sub_127F100` / `sub_127F180` mission save / restore (level, points, lock, type, 1, 1) | |
| debug / script actions | `sub_1398950` / `sub_1398990` raise one level (`sub_1271AC0`), `sub_1398970` / `sub_13989B0` lower one (`sub_1271AF0`) | class map: `ActionChangeNotoriety` |

The validator **`sub_1271A30`** thiscall(mgr; type), `retn 4`, gates every natural change: logic set, mgr+571, mgr+377 == 0,
land: mgr+580 == 0; naval: `sub_169DC80(dword_4E16E88+0x20, 3)` false and the player's ship context
(`sub_FB3220(sub_11CE080(mgr+576, 0), 0)` null or its +0x3A8 set).

### 1.3 Readers

| reader | function | what |
|---|---|---|
| getters | `sub_1239030` level, `sub_1239050` points, `sub_1238F40` points (0 unless mgr+572), `sub_138FB00` (via `sub_1239070`) "wanted" = level > 0 | 14 / 1 / 14 / 21 call sites |
| HUD | `sub_1272130`, `sub_1277570`: Scaleform `setLevel(naval level, naval points, threshold)`; `sub_1953F40` subscribes to mgr+504 and reads land (`sub_1239070(0)`, `sub_1238F40(0)` vs mgr+44); `sub_195EB90`, `sub_1964220`, `sub_196DF40`, `sub_191CCF0`, `sub_1942FD0` also call the getters (UI band 0x19xxxxx; their role not read one by one) | the setter posts the bus events they listen to |
| condition | `sub_FFCD40` / `sub_FFCD90` (vtable slot of `PlayerNotorietyCondition` 0x0268BEC8): level `op` value, ops < <= == >= > | mission / behaviour data |
| bribe price | `sub_191CC80` (land level 0..3 -> `dword_4E3C820` +11..+14) used by `sub_1923B30` | |
| naval | boarding choice `sub_130CA30`; `sub_14CB6F0`, `0x014C69D0` (naval level vs an object's threshold) | |
| telemetry | `sub_1097D10`, `sub_15DEF90` ("WANTED") | |

**AI reaction (soldiers, hunters).** NEGATIVE (as far as covered) for a direct reader in soldier AI:
METHOD = every code xref to the manager global (`XrefsTo(0x04DECBE0)`, 101 sites, 66 functions, all decompiled and
classified) plus every call site of the five getters. COVERED = direct loads of the global and calls to the getters.
NAMES = 0 soldier perception / detection functions among them (the earlier pass: `CanReact` `sub_1076110` and the
CRLDetect start `sub_131EF30` call no notoriety code). SKIPPED: a cached pointer to the manager or the logic held
elsewhere; data-driven consumers (the level descriptors' effect lists, `PlayerNotorietyCondition` in mission and
behaviour data, the 13 event-bus subscribers not opened). So the land level's effect on guards is data-driven at best:
**UNVERIFIED** which effects a level carries. The design does not depend on it: a change is applied through the
engine's own routes, so whatever a level does on the copy that earned it, it does on the partner's.

## 2. Co-op rule (decided 2026-12-01)

**One wanted level per kind (land, naval) for the pair.** A crime by either player raises it on every copy; a poster,
a bribe or a herald by either player lowers it on every copy.

Not chosen: "each copy shows max(own, partner); a clear counts only when both are clear" (the brief's recommendation).
The engine keeps one level and one points value per kind per copy, and applying the partner's level overwrites the
local one, so an "own" level would have to be a shadow meter outside the engine. Crimes add points at the shown level
with that level's thresholds and rate (`sub_13CEB80`, logic +228), which a shadow meter cannot attribute without
re-implementing the points math. And a poster torn on one copy would visibly not count while the partner is wanted.
The shared meter keeps the engine's own math on every copy and gives a clear rule to the players. At link-up (both
version 0) the more wanted value wins, which is the brief's max rule for the starting state.

### 2.1 Protocol

- Per kind each copy holds the shared value `(ver, level, points)` and the engine values it last saw.
- Every 100 ms: read the engine (`logic+216/+224`, `+188/+196`) and ask the validator `sub_1271A30(type)`.
  - Engine values differ from the last seen while the validator accepts: a **local change**. `ver = max(own, peers') + 1`,
    send at once.
  - A peer's value is newer: compare `ver`, then `level`, then `points` (every copy orders the same way, so two changes
    inside one round trip settle on the more wanted one). Apply it while the validator accepts.
  - Apply: a level change through the setter with lock 0, fx 1, release 1 (`sub_1276F20`'s lowering, `sub_126FB60`'s
    raise); a points-only change through `sub_13CEB80` (the crime paths). Read back; the read-back becomes the last
    seen, so the apply is not echoed.
  - The validator refuses (mission lock, forced scope, system off, naval away from the ship): neither send changes nor
    apply. When it accepts again, or a new NotorietyLogic appears (a reload), take the shared value. So a level forced
    by a mission scope stays on that copy, and `sub_1264630`'s restore is not sent as a player's change.
- Wire: STATE record `kNotoriety` (12), every copy to every peer, on change and at 2 Hz: format u8 (1) | land, naval:
  ver u32 | level i32 | points i32 | flags u8 (1 have, 2 free). N peers: the newest among them wins.
- A storm guard: more than 10 local changes of a kind in 5 s holds that kind's sends for the rest of the window (logged).

### 2.2 Open / unverified

- Live: the scenario's verdicts are in the evidence file. Naval is built and not run (the rig is on foot in Havana,
  where the naval validator refuses).
- Whether an effect list reacts to a level by changing the level again in a later frame (a loop across copies): the
  storm guard bounds it; not seen statically, not measured.
- Mission-forced levels set while the validator accepts (no lock, no scope) are sent as local changes: UNVERIFIED which
  missions do that.
- `AC4BFMP.exe`: not checked.

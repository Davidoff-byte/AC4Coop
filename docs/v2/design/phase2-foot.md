# v2 phase 2: on foot (port plan, 2026-11-28)

Source: the v1 port inventory of 2026-11-28 (read at `v1-final` = `f52e297`; line numbers are `src/phase1.cpp` unless a
file is named). Exit: **S-foot** (ARCHITECTURE s9): alias match >= 92 %, feet on the ground, 10 min alive, and a puppet
position error p95 that v1 never measured (v1 has no baseline: its closest number is `[Smooth]` maxD, 0.06-1.18 m on
pre-carry builds). So S-foot first records the error for v2 and the bar is set from that run, with the owner's look.

## What v1 does (kept)
| part | v1 | v2 |
|---|---|---|
| capture | `CaptureLocalState` 1655-1901: `m_GlobalMatrix` (Entity+0x10, 64 B), worldId, contextId, action alias / channel / layer, actionRatio, blend-in fields (evaluator +0x1C8/+0x1CC/+0x1D0/+0x1DC), timeScale, blend factors (n <= 46), ship lane | the same reads, through `engine/` wrappers with units; every frame from the game tick |
| wire | one 576 B PlayerState per frame; the receiver uses ~25 fields (inventory item 2) | records `kAvatarPose` (worldId, matrix rows) and `kAvatarAnim` (alias .. blends), NetId = owner << 24 \| 1 |
| spawn | `TrySpawnPuppet` 721-857: selector `*0x04DEEF90`, builder `*0x04DEEF94`, `DuplicationManager::Begin/End` around `RowSelector::Duplicate` 0x007A3BD0, `BuildEntityWithSelector` 0x005FAC00, `World::AddEntity` 0x0070E860, placement by matrix | same sequence, **once the fault below is understood** |
| drive | carry = 2 (`PuppetFightCarry` 2): behaviour component off, `m_DriveEntity` false, collision layer 40, matrix by `SetGlobalMatrixInternal` 0x00528200 with updatePhysics on the puppet's own update (`PuppetUpdatePhysics=1`, proven brain-s0:832-886) | the same, but **one writer**: everything on the puppet's own update (v1 also wrote the matrix from the player's update, 3405 + 13143, two threads); `m_DriveEntity` restored on despawn (v1 never did) |
| animation | action block 3035-3232 on the puppet's own update: `SetTargetAction` 0x006625D0 only on an alias change, seek `SetCurrentActionRatio` 0x00652640, the blend-in fix, blend factors with persistence 4, time scale | ported as is; alias match measured live 92-97 % (brain-s0:701-726) |
| interpolation | 32-ring, local arrival time, 100 ms delay, position lerp, rotation rows nlerped in the native basis (FromMatrix/ToMatrix rotated the puppet 90 deg, 17029-17034) | `core/interp` on host-time stamps, 100 ms (`PuppetDelayMs`). The 90 deg question is settled offline first: a unit test round-trips matrices through `HookMath::FromMatrix` / `ToMatrix`; if it is not the identity, rows are sent and interpolated instead of a quaternion |
| despawn | peer absent > 3 s, world change, vtable change; `RemoveFighter` + `World::RemoveEntity` deferred (DespawnLeaveFight, proven fight-target-drop:81-85) | `Removed{NetId}` event or link down > 3 s; the same deferred removal |

## Protocol change
The animation record is ~30 + 4 n bytes (n = blend count <= 46): up to 214 B, over the 64 B record cap. The STATE record
cap goes to 240 B (len is a u8; 241-255 stay invalid); the event cap stays 64 B (the reliable window holds 256 events
per peer). Golden vectors do not change.

## Open before porting the spawn (R2: no SEH around engine calls)
v1's first `BuildEntityWithSelector` access-violates in 4 of 7 sessions (`docs/evidence/puppet-spawn-fault-2026-11-22.md`
s1), timing-dependent (same builder and selector fault and then succeed 2 s later). v1 survived through its `__except`;
v2 has none, so the same call would crash the game. Facts: v1 builds on the player's Human update, which is an engine
worker running in parallel with other Humans' updates (up to 16 threads, AUDIT); the build reads the global row
registry (`word_2AC37B2`, `dword_2AC37A4`) and opens a per-thread duplication scope (TLS `[0x04DDF92C]` +0x18).
Hypothesis to test statically first: the engine builds entities only on one thread / phase, and a build from a worker
during the parallel update races it. Plan: (1) IDA: the engine's own callers of the builder's create/fill (vt +76 / +64)
and of `sub_A2D5A0`, and the thread they run on; (2) a game-thread command point outside the parallel Human update if
one exists (the tick's command queue runs wherever the tick runs today); (3) only then port the build, with a live
oracle: 20 spawns, 0 faults (v1: 4 of 7 first builds faulted).

### Static findings (IDA, AC4BFSP.exe SP, 2026-11-28)
- `sub_5FAC00` (BuildEntityWithSelector, only reference the vtable slot 0x01E577D4, no direct callers):
  `sub_7A22F0(sel)` resizes the selector's per-row byte array (sel+44, count sel+50) to the global row count
  `word_2AC37B2` (allocation through `sub_79E4C0`) and refills it from the row list; `sub_79DD50(sel)` ORs masks read
  from the global registry `dword_2AC37A4`; then the scope `sub_A2D5A0(0,1)`, create vt+76, fill vt+64, `sub_A2F320`,
  and `sub_7A2380(sel)` frees the selector's buffer through the allocator at `dword_2AC40F0` vt+20.
- The cached player builder / selector at `0x04DEEF94` / `0x04DEEF90` that v1 builds from are written only by
  `sub_12F9C90` (one caller, `sub_195E320`): it duplicates the selector under its own scope (`sub_A2D5A0(1,0)` ..
  `sub_A2F320`) and starts an async load (`sub_A2A6C0`, callback `sub_12CBE70` → `sub_12B3AC0`, which only decrements a
  pending counter at +1376 under a critical section). **The engine never builds an entity from that cache**: the only
  other reference is its atexit release (`sub_1E39190`). v1's puppet is the only user of it.
- The duplication scope is per thread (TLS), so builds on several threads are part of the design; the timing fault is
  therefore not explained by "wrong thread" alone. Without the faulting address (v1's diagnostics were built, never
  run) the cause stays open. In v2 a fault is not swallowed: `crash_ctx` records the address, registers and stack.
  Next: a DevTools spawn stress (20 build / remove cycles on the tick, `[Puppet] build n ok/fail`) on two copies;
  a crash there is the diagnosis the 2026-11-22 rig never produced.

### The pad guard is part of the spawn (IDA 2026-11-28)
`sub_18317F0` (BhvAssassin::AddToWorldInternal, the only caller of `PlayerPadManager::GetUnusedPadID` 0x00744CF0)
pre-zeroes a pad id, asks GetUnusedPadID for a free slot, stores it at this+63, then `sub_1B06CE0(entity, this+76,
pad)` and `sub_734500(padMgr, entity, pad)` (RegisterPlayer). The engine's candidate list is {0} only (v1 RE
2026-11-27), so for a second BhvAssassin body the call fails, the id stays 0 and the puppet registers on the real
player's pad. v1's detour (`LegacyPadIdHook`, phase1.cpp:19418-19461, code default 1) forces the first empty slot of
0..7 while the puppet marker is set. v2 ports it as a hook-manager FunctionHook: 0x00744CF0, expected
`55 8B EC 83 EC 08`, the marker an atomic pointer the detour only reads (R3).

## Order
1. Protocol cap change + avatar codec + `HookMath` round-trip test (offline).
2. `engine/avatar`: capture reads with units; `sync/avatar` sends pose + anim; a receive-side probe logs what arrives
   (no puppet yet). Check in S-link-like runs: records per second, alias stream.
3. The spawn RE above; then `engine/puppet` build / remove; `sync/avatar` spawns and drives.
4. S-foot with the v1 tools (`tools/scorecard.py` parses `[ActMatch]`), plus a position-error line.

# NavReplica: the partner's body walks itself (movement SDK phase 4 PoC)

Status 2026-12-13 after run 1: **rejected as the visual drive.** krys watched the run and ruled that the animations
must be near 100 % identical. Run 1 measured it with `tools/foot_metrics.py` on the viewer (log 15340): the partner's
actions matched only **34.9 %** on foot (27.6 % kept); the copy drive's bar is >= 92 %. Ground frames (ctx 4) had no
action copy at all, because a body that walks itself picks its own locomotion clips. Position passed (navrep_judge C1-C4),
but position is not the bar. The flag stays (default 0) as an experiment. The visual stays on the copy drive, and the
SDK's nav service is for engine presence only (`PuppetNav`: guards path to the partner). See "Decision" at the end.

Original status: built and unit-tested, never run in the game. It's behind `[Coop] NavReplica` (default 0) on
branch `feat/movement-sdk`.

## Why
Kamzik's advice was to drive co-op bodies through the engine's own movement, not by hooking or by writing
matrices. The v2 puppet today is a matrix write every frame (`puppet::Drive`, `SetGlobalMatrixInternal`), with
`m_DriveEntity` off and the animation copied in. The body never moves by itself, so the engine's nav location, ground
stage and steering stay empty for guards and perception.

The engine moves NPCs through their nav service. The v1 runs measured this as the one path that moves a body by itself
(`docs/v2/re/movement-stack.md` §1c). In the same runs, writing the player's ground input onto the puppet gave 0.0 m.

## What it does (engine/puppet_drive.cpp `DriveNav`, on the puppet's own Human update)
It runs on the ground only (peer ctx 4) and outside fight mode. Every other case takes the old path unchanged.

1. The behaviour component is ON, `m_DriveEntity` = true, and the collision filter is left alone. One frame for the toggle.
2. On entry it snaps to the peer once. After that there is no matrix write, except:
   - a snap when the planar error is > 3 m or |dz| > 2 m;
   - a blend toward the peer when the error is > 0.5 m, capped at 1.5 m/s. The cap is 4 m/s while we are > 1 m/s
     slower than a moving peer (v1's start boost). The blend moves the translation only and keeps our own rotation.
3. Nav: `movesdk::NavService` → `NavStart` → `NavLocate` → `NavigateTo(goal, class, dir)`.
   - The goal is the peer's position plus 0.45 s of its smoothed velocity, at least 2 m ahead while we are starting.
   - The class comes from `navrep::SpeedClass` (pure, tested in `test_navrep.cpp`).
   - The call is re-issued only when the goal moved > 0.5 m, the class changed, or 2 s passed.
4. Leaving the ground: the copy path takes over. It switches the behaviour back off and re-copies actions.

Deviation from v1: v1 took the speed class from the peer's packet intention (destSpeed, sprint). This port takes it from
the peer's measured planar speed (walk < 2.5 m/s ≤ run < 4.5 m/s ≤ sprint). UNVERIFIED.

## Oracle (written before any run): `py tools\navrep_judge.py <viewer phase1 log>`
On the viewer copy with NavReplica=1, over ground samples after the first 2 s of each ground segment:
- **C1:** own path is 80-120 % of the target path while the target moves. Steps > 1 m (snaps) don't count.
- **C2:** 0 snaps while moving.
- **C3:** p95 planar error ≤ 1.0 m.
- **C4:** the drive ran (`[NavRep]` calls > 0, notReady 0). If it didn't, the run is INVALID, not FAIL.

These are v1's checks. Self-tested on synthetic logs:
- 0.6 m lag: PASS.
- 1.4 m lag: FAIL.
- Stalled body: FAIL.
- No nav lines (the old drive, our control): INVALID.

## Run plan (needs a 2-copy slot)
- Two copies on one PC.
- Host: `NavReplica=1`, `PuppetNav=1`.
- The guest walks, runs and stops on open ground in Havana for 60 s.
- Then run the judge on the host log.

What's in place before then: the gate PASSed live (`docs/v2/evidence/movesdk-gate-2026-12-13.md`), the code builds,
and 154 tests have 0 failures.

## Known risks (from v1)
- Contexts that flicker at stairs and ledges: v1 used 400/300 ms hysteresis, which is not ported. Here every switch away
  from ctx 4 leaves nav mode.
- The facing argument's effect in motion is [U].
- NavigateToPosition's return value has no known meaning.

## Decision (2026-12-13, krys: "it has to be near 100% identical")
- The partner's body is animated from the peer's action stream (the copy drive, behaviour off), never by its own
  locomotion choice. NavReplica stays at 0.
- The new bar for on-foot animation identity: alias "kept" >= 98 % on every on-foot context with >= 50 scored frames
  (foot_metrics), up from S-foot's 92 %. Correction: the copy drive already measured kept 100.0 % / 98.9 % on foot in S-foot
  2026-11-28 (docs/v2/evidence/foot-2026-11-28.md); the 92-97 % I first quoted was v1's. "Kept" does not prove identity, so
  `tools/anim_identity.py` (I1 same action >= 98 %, I2 phase p95 <= 0.10) is the bar now; scenario `S-anim`.

# Release gate v2 (written 2026-12-10, before any gate run)

The owner (2026-12-10): "don't stop until you have a release ready version of the mod". This page says what "release
ready" means here, decided before the runs, so a run cannot move the bar. Everything is on one PC: two machines need two
people, and what only two machines can show is listed as a known limit, not as a pass.

## What ships

One package from `tools/package.ps1 -Overrides tools/two_machine/release.overrides -Tag release`, all binaries from one
clean commit: the launcher, the v2 Release ASI, the EOS bridge, the shipped ini with the overrides applied. The
overrides are the E4 kit's (`e4.overrides`: EosJamGuard=1, ClockLowRtt=1, CoordGate=1, SpawnGapMs=200, the four pinned
experimental keys at 0) plus whatever this gate credits. Every key the package sets is listed in its README.

Decision (2026-12-10): CoordGate=1 ships although its code default waits for E4 run 2. Reason: it guards a crash seen in
the field (E4 run 1, two threads in one statechart), and the one-PC record is no harm (CG run 4 PASS, CB run 1 0 crashes,
~680k gate runs per copy, 0 waits). Its crash fix itself stays UNVERIFIED until a two-machine boarding.

## Gate (each item PASS / FAIL, judged by the named tool)

| id | check | judge |
|---|---|---|
| R1 | Release ASI, DevTools ASI, bridge and launcher build from one clean commit; unit tests 0 failed; `v2_ini_check.py` PASS; the commit hook's spine gate VERDICT OK | build output |
| R2 | S-join arm 1 PASS (arm 0 CONTROL OK on record, 2026-12-09): `OwnJoinResync` credited, default 1 | `S-join.ps1` / `join_judge.py` |
| R3 | S-wave with -Gap 200 PASS and -Gap 1500 FAIL W1 (amendment 1: OwnJoinResync=1): `SpawnGapMs=200` credited on one PC | `S-wave.ps1` / `wave_judge.py` |
| R4 | S-release PASS with the **packaged** ini (not the repo template) and the packaged Release ASI | `S-release.ps1` |
| R5 | Guards soak on the release build + packaged ini: S-shipped PASS, 0 crash contexts | `S-shipped.ps1` |
| R6 | Sea soak on the release build + packaged ini: S-sea-defaults PASS, 0 crash contexts | `S-sea-defaults.ps1` |
| R7 | Package lint: zip lists exactly the expected files; ASI / bridge / launcher hashes equal the tested builds; no game files, dumps, logs or IDA data; `eos.ini` only under `files\eos\` | `tools/release_lint.py` (new) |
| R8 | Launcher install into a scratch game folder (no game started): files land, the ini carries every override | the launcher's offline check (E3 path) |

A FAIL is fixed and the item re-run; a fix that touches the ASI re-runs R4-R6 on the new build. A scenario that cannot
judge (INVALID) is fixed in the rig, not passed.

## Known limits (stated in the package README, not gate items)

- Two machines: E4 run 1 FAIL (boarding crash, fixed by CoordGate, unverified there); E4 run 2 not run. Relay loss and
  sub-second relay silences are unmeasured on two machines.
- The gear crash fix (79a6fd0) is not re-staged (needs an outfit change during a run).
- Features listed "built, default off" in STATUS.md stay off.

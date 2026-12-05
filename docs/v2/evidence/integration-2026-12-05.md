# Integration runs on the merged rewrite/v2, 2026-12-05

## Setup
- **What runs:** each feature's own pre-registered scenario, unchanged, on the merged build.
- **Where:** two (or three) copies on one PC, the Havana boot save `D:\AC4-RE\saves\havana-checkpoint-20261129-070951`.
- **Defaults:** the shipped `v2\AC4Coop.ini` with the 2026-12-05 defaults. Older scenarios pin the pre-sea defaults
  themselves (`old_defaults.ps1`).
- **Logs:** queue logs `%TEMP%\queue38.log` and `%TEMP%\queue39.log`; outputs `%TEMP%\int_<name>.txt` and
  `%TEMP%\int39_<name>.txt`.

## queue38: merge commit d515881 (before the review fixes)
- **Builds:** DevTools `bin\v2\DevTools-run26` A3C50C46; Release 7D713B00 (logged `commit=d515881 tree=clean`).

| run | scenario | verdict | numbers |
|---|---|---|---|
| release | S-release (Release ASI) | **PASS** | S-boot PASS, S-link PASS (downs 0/0, clock offset p95 15 us) |
| three | S-three (3 copies, `Players=3`) | **PASS** | joiners self 1 and 2, recovered downs 0/0/0 |
| assassin | S-assassin -Pair 1 -Near 1 | **PASS** | A, V, Mc True; Ma 2/2; Mb 0.141 s |
| hitfx | S-combat-own arm 1 -HitFx 1 | **INVALID** | The provocation reached no guard: the guest's lifehit did nothing (life 36 -> 36), so there were 0 native hits and the FX check had nothing to compare (needs >= 3). Re-run in queue39. |
| notoriety1 | S-notoriety -Arm 1 | **PASS** | leader commands 4/4; each follower matched in 0.22-0.27 s |
| travel | S-travel | **PASS** | F1-F3, K0-K2, B1-B3 True; 0 crash contexts. L True by the scenario's travel rule (raw S-link FAIL: the travel reloads the world) |

- **Queue38 stopped after travel.** The rest of its runs (rewards, appearance, boardghost, forts, fortcapture) cover code
  the review fixes changed (7dd3205), so they run on that build in queue39.

## queue39: 7dd3205 (the review fixes, `review-2026-12-05.md`)
- **Builds:** DevTools `bin\v2\DevTools-run27` 62AA9783; Release `bin\v2\Release-run27` 25D12D1A.
- **Order:** assassin (the pair state machine changed: S7), hitfx (re-run), rewards, boardghost, forts, fortcapture,
  appearance. Then the regression: release, three, shipped, ghostneutral.

| run | scenario | verdict | numbers |
|---|---|---|---|

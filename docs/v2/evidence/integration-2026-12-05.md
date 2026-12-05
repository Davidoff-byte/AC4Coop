# Integration runs on the merged rewrite/v2, 2026-12-05

## Setup
- **What runs:** each feature's own pre-registered scenario, unchanged, on the merged build.
- **Where:** two (or three) copies on one PC, the Havana boot save `D:\AC4-RE\saves\havana-checkpoint-20261129-070951`.
- **Defaults:** the shipped `v2\AC4Coop.ini` with the 2026-12-05 defaults. Older scenarios pin the pre-sea defaults
  themselves (`old_defaults.ps1`).
- **Logs:** queue logs `%TEMP%\queue38.log` through `%TEMP%\queue49.log`; outputs `%TEMP%\int_<name>.txt` (queue38) and
  `%TEMP%\int<NN>_<name>.txt`.

## Result (final build 223820c unless stated; every verdict below is the scenario's own, earlier verdicts stand)
| feature (key) | scenario | final verdict |
|---|---|---|
| shipped defaults (on-foot stack + the sea and world flags) | S-shipped, S-ghostneutral, S-release | PASS, PASS (71eba1c); S-release PASS on 223820c, 89325e2 and d51b52c (FAIL on 71eba1c: review fix E10, fixed) |
| 3-4 players (`Players`) | S-three | PASS twice (d515881, 71eba1c) |
| assassination pairs (`AssassinPair`) | S-assassin | PASS (FAIL on 7dd3205: crash on a freed target, fixed 5a19901; INVALID once on the rig) |
| hit FX (`HitFx`) | S-combat-own + FX check | **not working**: the fight passes, the replay makes no FX or sound (F2 0/4) |
| shared wanted level (`SharedNotoriety`) | S-notoriety arm 1 / arm 0 | PASS / PASS (d515881 / 223820c) |
| travel together (`TravelFollow`, `TravelKey`) | S-travel | PASS (d515881) |
| plunder for both (`SharedRewards`) | S-rewards | PASS run 3 with `PropCacheGuard=1` (run 1 FAIL: fix e6ca339; run 2 FAIL: guest crash 0x00539D6E) |
| stand on the partner's ship (`WalkPartnerShip`) | S-board-ghost | PASS (71eba1c) |
| the partner's Jackdaw look (`PeerShipLook`) | S-appearance | **not working**: INVALID, 0 keys applied on the ghost |
| fort tower hits (`Forts`) | S-forts | PASS with `DeadListenerGuard=1` (FAIL on 71eba1c: host crash 0x00519E66; FAIL on count once) |
| fort capture (`FortCapture`) | S-fortcapture | not verified: the rig cannot stage a land capture (INVALID, 3 runs) |
| crash guard (`DeadListenerGuard`) | S-forts | no crash in 2 runs with it; never fired, so not shown |
| crash guard (`PropCacheGuard`), on by default from d51b52c | S-rewards run 3, S-release | no crash with it on (S-rewards run 3: 26 releases resolved again on the guest); S-release PASS with it on by default (d51b52c) |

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
- **Builds:** DevTools `bin\v2\DevTools-run27` 62AA9783; Release `bin\v2\Release-run27` 25D12D1A. After rewards (07:06:47)
  both staged files were swapped to 71eba1c (5a19901 + the S-combat-own rig amendment): DevTools 983A1FE4, Release
  19DCB95B. boardghost and the runs after it ran on those.
- **Order:** assassin (the pair state machine changed: S7), hitfx (re-run), rewards, boardghost, forts, fortcapture,
  appearance. Then the regression: release, three, shipped, ghostneutral.

| run | scenario | verdict | numbers |
|---|---|---|---|
| assassin | S-assassin -Pair 1 -Near 1 | **FAIL** | S-boot FAIL: 3 crash contexts on the guest (read fault 0x01507E85 in CanAssassinate). The rig's target 2EBEC090 had been reported freed by the ownership scan 4 log lines before phase S, and the engine read its stale father matrix. A, V, Mc False; N 0. Fix in 5a19901: the assassin wrappers need live bodies (`review-2026-12-05.md` A1). Re-run in queue40. |
| hitfx | S-combat-own arm 1 -HitFx 1 | **INVALID** | Same as queue38: the guest hit the guard's body from 7.8 m (it had walked ~6 m since the target pick), past R-own-4's 8 m engage bar. The host applied the hit (36 -> 31), but 0 engage lines and 0 native hits. Rig amendment 71eba1c: the provoker goes 2 m from the body first. Run 3 in queue40. |
| rewards | S-rewards (run 1 ever) | **FAIL** (G1, G2, P1, P2) | G3, G4, D (30/30), L (11 stalls, all inside reloads), C pass. **G1/G2: 0 judged gates.** The guest's bound AI hull keeps its own max, 10.0 where the host's is 350.0: the Naval mirror copies the hull, not the max. So the rig's "100 % of max" guest hit did 10, and in S no ship sank by a ghost hit. Ship #0 sank by the host's own last hit (att ours); #1 never sank before the AI sank the host's Jackdaw (413 s); #2 sank 1023 m from the host, where the ghost is unspawned (att none). After S, 2 of 2 ghost sinks with a fresh host hit swapped and rolled, and 4 of 4 without one stayed shut (not judged). **P1/P2:** every decision matched (7 + 10 not eligible). But on all 13 grants the count read right after the give was unchanged, while each next grant's "before" was exactly +100: the give lands later. Fix e6ca339: the guest's hit uses the host's max (`ships::HostMaxHull`); the count is read again until it lands. Amendment 1 (P1/P2 use the landed line, same bar). Re-judged run 1 with it: still FAIL. Run 2 in queue41. |
| boardghost | S-board-ghost (run 1 ever) | **PASS** | Builds 71eba1c (DevTools 983A1FE4). S0, W1, W2, LV, P, V, L, C pass. Held on the moving ghost: 118/118 lines, deviation p50 0.50 m, p95 1.67 m, max 1.72 m (bar 2.0); the ghost moved 463 m at 8.3 m/s; left 19.3 m off. writes native 0, fail 0, boards 2 |
| forts | S-forts (shipped defaults: the sea flags now on) | **FAIL** (C, L, T3, T4) | V, T1 12/12, T2 12/12 (lag median 5.9 ms), N0 pass. **The host crashed** 22 s into S at 0x00519E66, when its dev hit felled tower (-6420.8, 799.0) (health 30 -> -60). The tower's state enter `sub_1A54760` broadcast through `sub_66B3D0` -> `sub_65C2F0` to its owner's listener list. One listener was guard replica body 2FE2FB30, built 277.0 s and freed by the engine at 286.0 s (`[Own] detach 0000003A (freed (scan))`; first dword 0xC). The event's listener call 0x0064A080 (our hit-watch detour, original first) passed it to `sub_5220E0` -> `sub_5210A0`, which reads the receiver's component list. T3/T4 follow from the crash. The replica churn is not new: run 6 (PASS, 12-01) had 84 builds and 269 freed-scan. Guard ee101cd: `[Coop] DeadListenerGuard` (default 0). Re-run with it on in queue42. |
| fortcapture | S-fortcapture | **INVALID** (as runs 1-2) | K0 True: the fort's towers fell on both copies before K, 0 crash contexts. K1 False: the host never turned the fort friendly; the rig cannot stage the land capture. L, C pass. `FortCapture` stays not verified live. |
| appearance | S-appearance (run 1 ever) | **INVALID** (D) | L, C, V, CTRL, R pass. D False: the host sent 3 different selections (ver 1 empty before its Jackdaw loaded, ver 2 18 keys, ver 3 17 keys after a world reload); the judge needs one. Beyond D, the look did not apply: all 3 read-backs after the look turned on show the ghost's selector set (sel 1) but **0 keys** (hash 811C9DC5 = empty), on both copies. So A1/A2/ALL would fail regardless. Frames P0-P3 show the deck, not the ghost. `PeerShipLook` stays default 0, recorded as not working. |
| release | S-release (Release 19DCB95B) | **FAIL** (B3, B4, L5) | B1, B2 (32 sites, 0 refused), B5 (0 crashes) pass. Neither copy reached the world: "boot pad: 0 polls answered, save chosen 0, real pad took over 1" on both. This PC reports an XInput pad 0 connected that nobody touches, so the review's E10 takeover (on connection) stood the boot pad down at once. queue38 (d515881, before E10) passed. Fix 223820c: the real pad takes over on its first input. Re-run in queue43. |
| three | S-three (3 copies, `Players=3`) | **PASS** | DevTools 983A1FE4. S-boot PASS on all three; T1-T7 True; joiners self 1 and 2; recovered downs 0/0/0 |
| shipped | S-shipped (the shipped template: the on-foot stack plus the new sea defaults) | **PASS** | L, D1-D5. 57 keys, role changes host 88 / guest 66, max 3 per key, 35 keys the guest owned, 0 overlapping; puppet spawns 1 each; guest replay cloneFail 0, submitFail 0. First S-shipped run with the 2026-12-05 defaults. |
| ghostneutral | S-ghostneutral | **PASS** | L, C, V, GF1, GF2: AI hits on the ghost 1.63/min before -> 0.00/min after; host hull 12000 throughout. 0 crash contexts |

## queue40-47: re-runs on the fixes
| queue | build | runs |
|---|---|---|
| 40 | 71eba1c, DevTools `DevTools-run28` 983A1FE4 | assassin (A1 fix 5a19901), hitfx (rig amendment 71eba1c) |
| 41 | e6ca339, DevTools `DevTools-run29` 40090A70 | rewards run 2 (S-rewards amendment 1) |
| 42 | ee101cd, DevTools `DevTools-run30` 00048766, ini = the template with `DeadListenerGuard=1` | forts |
| 43 | 223820c, Release `Release-run31` 64785A38 | release |
| 44 | 223820c, DevTools `DevTools-run31` 7DBA9F10 | assassin, hitfx |
| 45 | 223820c, DevTools `DevTools-run31` 7DBA9F10 | notoriety arm 0 (the control; never run before) |
| 46 | 223820c, DevTools `DevTools-run31` 7DBA9F10, ini = the template with `PropCacheGuard=1` | rewards run 3 (S-rewards amendment 2, aa9877a) |
| 47 | 223820c, DevTools `DevTools-run31` 7DBA9F10, ini = the template with `DeadListenerGuard=1` | forts again, unchanged (run 42 failed on the minimum count only) |

| run | scenario | verdict | numbers |
|---|---|---|---|
| assassin (40) | S-assassin -Pair 1 -Near 1 | **INVALID** (A: no assassination) | L PASS, 0 crash contexts. Target 35E62270 at (48.2, -74.6): `GroundNear` found no ground 1.2 m or 0.9 m from it, so the rig put the guest 2.2 m and then 1.9 m away. CanAssassinate refused all 3 tries (step 3; the Alive gate passed, it would give step 1). Run 6's kill came at 0.9 m. Re-run unchanged in queue44 (the scenario allows it on INVALID). |
| hitfx (40) | S-combat-own arm 1 -HitFx 1 (amendment 2026-12-05) | S-combat-own **FAIL** (C2R); FX **INVALID** (E 1) | The amendment worked: the provoker went 2 m from the body, and guard 00000016 engaged 0.02 s after the guest's hit. It then hit the guest only once in 25 s (C2R needs >= 2). C6R 420 pairs p95 0.28 m; C7R 1/1 (+0.060 s); V, C1, C3, C4, C5, L pass. FX: 1 native hit, StartFX provoker 5 / watcher 2, so the host ran StartFX for the relayed hit. Fewer than 3 native hits, so not judged. One more run in queue44. |
| rewards (41) | S-rewards run 2 (amendment 1) | **FAIL** (C, L) | **The guest crashed** 76 s into S at 0x00539D6E (read of BFB03FFF); its log's last line is a replay-built hull (0080000C). This is the open crash `PropCacheGuard` guards, its third time, each on the guest right after a replay build. Up to the crash, the run-1 fixes held. Judge run on the partial S, for information only: ghost-hit sink 00800005 swapped 1 rolled 1 (G1 1 of 1, bar >= 2); not-eligible sink 00800001 left shut (G2 1/1); G3, G4 pass; P1 1 granted and landed (+100 in 16 ms), 1 not eligible (bar >= 2 granted); P2 pass; D 4 of 5 (the 5th was sent just before the crash). Amendment 2 (aa9877a): run 3 with `PropCacheGuard=1`, checks unchanged. Queue46. |
| forts (42) | S-forts, `DeadListenerGuard=1` | **FAIL** (T1, T2 on count) | L (4 stalls, all inside reloads), C (0 crash contexts), A, V, T3, T4, N0 pass. T3: 8 towers matched, the 7 normal ones hit on both, max \|dh\| 0. T4: both copies' fort left the world 0.0 s apart, 7 of 7 normal towers disabled on both. **T1/T2: 5 dev hits in S, bar >= 8** (5/5 sent, 5/5 replayed, lag median 5.7 ms). The host reached the fort 74 s before S, so 73 of the run's 78 hits fell before S; over the whole run 78/78 sent and 78/78 replayed ok, as in run 6. No crash; the guard was on (`[Own] dead listener guard on`) and never fired (`deadRecv=0`) while the engine freed 74 guard bodies (`freed (scan)`), so its live effect is not shown. Re-run unchanged in queue47. |
| release (43) | S-release (Release 64785A38, logged `commit=223820c tree=clean`) | **PASS** | B1-B5 on both (32 hook sites, 0 refused; 60.3 Hz; 0 crashes), S-link L1-L6 (downs 0/0, clock offset p95 20 us). Boot pad: 2100 / 2200 polls answered, save chosen 1, real pad took over 0 on both: the idle pad 0 no longer stands it down (fix 223820c). |
| assassin (44) | S-assassin -Pair 1 -Near 1 | **PASS** | S-boot, S-link L1-L6 PASS; 0 crash contexts (A1 fix 5a19901 in). A, V, N 2, **Ma 2/2**, **Mb 0.093 s**, Mc. Guest try 1 refused (step 3), try 2 assassinated (step 0, answer 1, type 77) guard 00000016. |
| hitfx (44) | S-combat-own arm 1 -HitFx 1 (amendment 2026-12-05) | S-combat-own **PASS**; FX check **FAIL** (F2 0/4) | S-combat-own: L, V, C1, C2R 4 hits by guard 00000016, C3, C4, C5, C6R 419 pairs, C7R 4/4 (+0.057..+0.089 s). FX: E 4 native hits on the guest, each captured and sent (F1), the host's StartFX ran 8 times (F3: 2 per replay, the target's own pack and then our own player's pack, the 75704eb fallback), but **all 4 replays gave fx 0 and sound 0**. The replica attacker on the host has no weapon at HumanGround+8 (weapon 00000000; the guest's owner body has 2EA20F20), so the sound set lookup `0x00F9DDA0` gave none. IDA: StartFX `sub_1260540` needs the source's HumanFXPack (`sub_5220D0`), then `sub_124FEC0` gets the resource through the getter and `sub_692C70` builds the instance on the source's +0x5C manager; the log does not say which step returned nothing. **HitFx stays default 0, recorded as not working**; the next step is a live probe of h / manager per step. |
| notoriety0 (45) | S-notoriety -Arm 0 (the control) | **PASS** | L, C (0 crash contexts), N1, V0. With the module off, neither copy followed the other's raise to level 3 in 6 s (F1, F3: 25 polls each, stayed 0), so the 0.22-0.27 s follows in arm 1 (queue38) are the key's. Leader commands 4/4 status 0. |
| rewards (46) | S-rewards run 3 (amendment 2: `PropCacheGuard=1`) | **PASS** | L (L6R: 10 stalls, all inside reloads), C (0 crash contexts), V, **G1 5/5** ghost-hit sinks swapped and rolled, **G2 5/5** not-eligible sinks left shut, G3 0, G4 0, **P1 15/15** decisions (8 granted and landed +count, 7 not eligible), **P2 15/15** (7 granted and landed, 8 not eligible), **D 30/30**. Hits: host 81 on 7 ships, guest 121 on 13. The guard: guest 56 replay ship builds, 26 state-4 prop releases resolved again, host 30; no crash (run 2 crashed in the same function, frame 0x013EE7BE in `sub_13EE7A0`). |
| forts (47) | S-forts, `DeadListenerGuard=1`, unchanged | **PASS** | L (L6R: 4 stalls, all inside reloads), C (0 crash contexts), A, V, **T1 12/12**, **T2 12/12** (lag median 7.7 ms, max 17.9), T3 (8 towers matched, 7 hit on both, max \|dh\| 0), T4 (both forts left the world 0.0 s apart, 7 of 7 normal towers disabled on both), N0. The guard never fired (`deadRecv=0` on both) while the engine freed 117 (host) / 240 (guest) guard bodies; its live effect is still not shown, and it did no harm. |

## queue48-49: the final Release builds
| run | scenario | verdict | numbers |
|---|---|---|---|
| release (48) | S-release (Release D9FED142, logged `commit=89325e2 tree=clean`), shipped ini | **PASS** | B1-B5 on both (32 hook sites, 0 refused; 60.4 / 60.3 Hz; 0 crashes), S-link L1-L6 (downs 0/0, clock offset p95 20 us, max 27), 0 crash contexts |
| release (49) | S-release (Release B4948E5B, logged `commit=d51b52c tree=clean`), shipped ini with `PropCacheGuard=1` as the new default | **PASS** | B1-B5 on both (33 hook sites, 0 refused; 60.5 / 60.3 Hz; 0 crashes), S-link L1-L6 (downs 0/0, clock offset p95 17 us, max 19), 0 crash contexts. Both logs print `[Coop] PropCacheGuard=1` and `prop cache guard on`. A boot-and-link test: no replay ship was built, so the guard was not exercised here. |

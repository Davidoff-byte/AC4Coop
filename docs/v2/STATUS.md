# AC4Coop v2: status (2026-12-10; hand-off addendum 2026-12-18)

Branch `rewrite/v2` (fork). The v2 ASI is `bin\v2\Release\AC4Coop.asi` (from `v2\AC4Coop2.vcxproj`); DevTools builds
add the test pilot and the `[Dev]` keys. Settings: `v2\AC4Coop.ini` (every key documented in `v2\core\config.cpp`; a
missing key takes the code default). Design: `docs/v2/ARCHITECTURE.md`, `docs/v2/design/`. Evidence: `docs/v2/evidence/`.

"Verified" means a pre-registered scenario passed (two copies on one PC, the Havana boot save) unless stated.
Two machines: E4 run 1 (2026-12-08, over EOS, the owner and a friend on different networks) FAIL: the link held (rtt
~129 ms, host relayed), ship sync was good, enemies and combat were rough, and the guest crashed when both boarded one
ship (`eos-core.md` "E4 run 1"; the testers' old inis had 7 unverified features on). E4 run 2 (kit b9fa0ea-e4, with
`CoordGate=1` and `SpawnGapMs=200`) has not run.

All eight feature branches are merged (d515881). The merged build was reviewed (`docs/v2/evidence/review-2026-12-05.md`)
and every feature's own scenario ran again on it (`docs/v2/evidence/integration-2026-12-05.md`). Unit tests 2726/2726.

2026-12-08, the owner: "turn all working features on by default". 25 keys with a PASS on record now default on in code and the shipped ini: `[Net] JoinerClock`, `VpnCode`; `[Coop] PuppetPauseIdle`, `PuppetGear=2`, `AssassinPair`, `AssassinPairExact`, `PauseBeat`, `PlayerStatus`, `MissionObserve`, `SaveFollow`, `HitFx`, `ShipReserveWorld`, `PeerShipWater`, `PeerShipSails`, `PeerShipFire`, `WalkPartnerShip`, `SharedNotoriety`, `SharedRewards`, `SharedCollect`, `SightOwnerRecheck`, `ActionNullGuard`, `PartnerMarker`, `RegroupKey=117` (F6), `TravelFollow=2`, `TravelKey=120` (F9). Boot check with the shipped ini: S-boot + S-link PASS (`polish-2026-12-07.md`). Remarks below that say "default 0" for these keys predate the flip. Still off: PeerShipDeck (soak FAIL), PvpShips (opt-in), the five built flags and PuppetNav (FAIL / INVALID / UNVERIFIED), keys with no PASS (HiredSync, SmokeSync, GhostFaction, ShipRemoveByRequest, PeerShipKeepFar, Combat), guards that never fired (OwnedSpecRedirect, ClientLookupGuard), AutoContinue (the owner's 0).

2026-12-09, by the same rule: `PuppetOverlay` (S-aim run 3), `HiredSync` (S-hire run 1) and `SmokeSync` (S-smoke run 4) passed with their negative controls and default to 1.

## Since 2026-12-12 (added 2026-12-18 for the hand-off; the tables below were last updated 2026-12-11 to 12-13 and do not cover the rows here)

Detail: the commits named here and the design / evidence notes they add. Branches and what is open: `START-HERE.md`.

| work | where | state |
|---|---|---|
| ship type / livery, damage stages, cripple, re-entry (`ShipLook`, `ShipDamage`, `ShipCripple`, `ShipReentry`, all 0) | merged (`d046f5e`) | built, unit-tested, **not run in the game** (`design/ship-sync.md`) |
| ship accuracy battery: S-naval, S-board-real, S-sea-ai, S-crewdeck arm 1 | `feat/movement-sdk` build | all PASS 2026-12-15 (`evidence/ship-battery-2026-12-15.md` on that branch) |
| duplicate crew after travel (`CrewKeep`, 0) | merged (`c7c692f`) | duplicates T 137 -> 2-3; registered judge still FAIL on its O bar; default stays 0 |
| travel hang on a NaN crew pose | merged (`4392b80`, `WriteGuard=1`) | 3 travels, no hang, 0 NaN writes (krys run C) |
| late ghost / floating crew (`PeerShipHold`, `PeerShipReAdd`, `PeerShipWater=2`, `CrewDeckDrawn`, `TravelSpread`, `TravelSpreadStepCm`, all 0) | merged | S-ghostgap arm 1 run 1 PASS over 1 travel only; the rest built, not judged |
| civilians and animals (`CivilianRelay`, `AnimalRelay`) | merged (`43c5cad`) | S-civ arm 0 / 1 / 1 -Animals PASS (integrator report). `CivLoadRadiusM`, `CivLoadKeepM`, `CivKeepPaired`: built, not live |
| cabin outfit / sword change (`SwapKeepsWorld`, `SwapHidePuppet`) and outfit relay (`PuppetLook`) | merged | live: 15 outfit swaps, partner rebuilt in <= 1.9 s, no crash |
| the partner's own sword (`PuppetWeaponItems`, `PuppetWeaponTemplates`, `PuppetWeaponLoad`, `PuppetWeaponMeshSwap`) | merged | built; not verified on screen (`design/customization-relay.md`, "Where we stopped") |
| F11 item / outfit / character panel in the ASI (`[Hotswap] Enabled`) | merged (+1 commit on `feature/coop-hotswap`) | live: 273 items, outfit swap visible |
| dead guards that stand up (`ReplicaDieContext`, 0) | merged (`2c32ab0`) | live 12-13 refused rc -5; the CanDie fix of 12-14 is static only |
| movement SDK, NavReplica | `feat/movement-sdk` | NavReplica rejected as the visual drive (alias match 34.9 %) |
| animation identity (`PuppetRetarget`) | `feat/movement-sdk` | S-anim run 2 PASS: 100.0 % / 100.0 % (2026-12-15) |
| object spawn SDK | `feat/object-spawn` (in `feat/coop-sdk`) | gate PASS in game, 8/8 spawns PASS |
| the co-op SDK `v2/sdk`, spawn feed, plugins | `feat/coop-sdk` | gates green; per-function identity 3137/3137 vs the base build |
| co-op classes (`CoopClasses`, 0) | `feat/coop-sdk` | run 1: C1, C2 PASS on two copies; C3-C5 not judged |
| SDK audit fixes | `feat/coop-sdk` (`6aec552`) | unit tests with a mutation check; not separately run live |

## On by default
| feature | keys | verified by |
|---|---|---|
| link (UDP, host / join / manual), clock, reliable events | `[Net] Mode` | S-link, unit tests 2726/2726 |
| the partner's body (stream, puppet, animation) | `Avatar=2` | S-foot (`foot-2026-11-28.md`); parkour: S-freerun run 2 PASS 2026-12-07 (host free-running and climbing in Havana: applied-pose error p95 0.029 m, vertical 0.016 m, 0.67 snaps/min, worst context 92.3 % kept; `polish-2026-12-07.md`) |
| guards by ownership, combat, kills both ways, stealth hand-over | `Guards=2`, `OwnCombat`, `OwnConflict`, `ReplicaAliasKeep`, `ReplicaHold`, `OwnRebody`, `ReplicaBlind`, `OwnNear`, `ReplicaSpawn`, `GuardKeyBind` | S-handover, S-combat-own, S-kills-own, S-stealth, S-shipped (`shipped-2026-11-29.md`; S-shipped PASS again on the merged build with the 2026-12-05 defaults) |
| the host's AI ships on the guest (binding, replay, smooth drive) | `AiShips`, `ShipReplay`, `BuildLock` | S-sea-ai runs 18 / 28 (`sea-ai-2026-11-30.md`) |
| the guest declines its own naval traffic in the shared area | `GuestShipTraffic=0` | v1 T1 |
| the partner's Jackdaw (ghost ship) | `PeerShip=1`, `ShipReplaySettleMs=15000` | default since 2026-12-05 (the owner's call: defaults soak runs 7-8 between them passed every check, 0 crashes in 110 min). S-sea-ghost, S-ghost-build PASS. The engine unspawns the ghost at ~975 m |
| naval combat by ownership (AI ships' hulls, cripple, sink, AI hits on players) | `Naval=1` | default since 2026-12-05. S-naval run 4 PASS; soak N1-N3 / N5 PASS. An AI ship's hit on a partner's ghost is relayed only if that partner hit that ship within 180 s |
| AI ships ignore the partner's Jackdaw | `GhostNeutral=1` | default since 2026-12-05. S-ghostneutral run 6 PASS (13.9 -> 0.00 AI hits/min), PASS again on the merged build (1.63 -> 0.00); soak run 7: 0 hits in 55 min (run 6 without it: 220, and the host sank). The AI target filter `sub_1232260` refuses the ghost |
| boarding crosses copies | `Boarding=1` | default since 2026-12-05. S-board run 3 PASS (plumbing: the sub-chart's events). A real start: S-board-real run 2 PASS (2026-12-06, play75 f00b221e): the host's B press beside a crippled ship started the engine's boarding (state 08 -> 18, HUD "kill enemy crew 0/5"), the guest's copy entered boarding 5.4 ms later and held, 0 crash contexts. The fight and the capture menu are not judged |
| weather and time of day follow the host | `WorldWeather=1`, `WorldTime=1` | default since 2026-12-05. Soak W 0.98-0.99, T2 482-495 of ~490; S-world run 1 PASS |
| crash guards | `NavNullGuard=1` (0x01A64ADA), `PropCacheGuard=1` (0x00539D6E) | NavNullGuard: default since 2026-12-05 (in the soaks; has not fired yet). PropCacheGuard: default since later on 2026-12-05 (the owner's call): no crash with it on (defaults soaks: 80 releases resolved again; S-rewards run 3: 56 replay builds and 26 releases on the guest, where run 2 without it crashed in the same function); S-release on this build: `integration-2026-12-05.md` (queue49) |
| fort tower hits cross copies | `Forts=1` (needs `PeerShip`) | default since 2026-12-06 (the owner). S-forts run 6 PASS (2026-12-01: 78/78 hits replayed, the 7 normal towers fell on both copies with equal health). On the merged build with the sea defaults: FAIL, the host crashed at 0x00519E66 (see Open); with `DeadListenerGuard=1`: FAIL on T1/T2 count only (the host reached the fort early: 5 of 78 hits fell in S, all 78 replayed), then PASS unchanged on 223820c (T1/T2 12/12, lag median 7.7 ms; T3, T4; 0 crashes) (`docs/v2/design/forts.md`, `forts-2026-12-01.md`) |
| crash guard | `DeadListenerGuard=1` (0x00519E66) | default since 2026-12-06 (the owner, so FortCapture works). ee101cd. In 2 S-forts runs (no crash in either); it never fired (`deadRecv=0`) while the engine freed 74-240 guard bodies a run, so its live effect is not shown |
| the partner's ghost wears the partner's sails, figurehead, wheel and upgrade parts | `PeerShipLook=1` (needs `PeerShip`) | default since 2026-12-06 (the owner). works, read-back fixed (2026-12-06, play75 f00b221e): S-appearance run 3 CTRL, A1, A2, ALL, R True on both directions (every ghost after the look: the partner's 17 keys in order plus the engine's slot-33 key), 0 crash contexts; INVALID on D (each copy sent 3 versions while booting). Run 4 PASS under amendment 3 (D judges the last send): D, CTRL, A1, A2, ALL, R, L, V, 0 crash contexts; the mirror direction too. The test rotates the same key set (both copies run one save), so a visibly different ship is not shown yet. Run 1 (merged build) INVALID: the read sat after the build cleared the selector. RE: `docs/v2/design/ghost-appearance.md` |
| who wears which sword / pistols (step 1 of the weapon relay, a measurement) | `PuppetWeaponItems=1` (needs `PuppetLook`) | built 2026-12-13 on feature/customization-relay, default 0, not run live. Each copy sends its worn weapons' item ids (WeaponComponent+0x38); the other logs `[GearItem]` same/diff and loaded-here per WeaponType. Step 2 (the partner's own sword on the puppet) needs the item -> template table, not found yet. RE + test: `docs/v2/design/customization-relay.md` |
| the partner's own sword / pistols / rope dart / blowpipe on its puppet (step 2) | `PuppetWeaponTemplates=1` (needs `PuppetGear`, `PuppetLook`, `PuppetWeaponItems`) | built 2026-12-13, default 0, not run live. The item table (EconomicSystemSettings, repository embedded at +0x3C) is found by a read-only walk of the engine handle table; a different partner weapon is instantiated from its template only when that is loaded here. Their use (throw, hit, dart effects) is not relayed. `docs/v2/design/customization-relay.md` |
| the guest's copies of the host's AI ships take the host's max hull (HUD bar, cripple point) | `NavalMaxMirror=1` (needs `Naval`) | default since 2026-12-06 (the owner). S-naval run 6 PASS with it on (2026-12-06, 4c8f695 build 9d5f3631): max equal 2544/2544, hull/max ratio 2505/2505, the host's cripple shown 1/1, N1-N5 unchanged; negative control with it off: max equal 1071/1887 (350 vs 10). The engine's own max setter `sub_121F2F0` (GcLShip vt +0x130) |
| a fort captured on one copy is captured on the other | `FortCapture=1` (needs `Forts`) | default since 2026-12-06 (the owner), with `Forts` and `DeadListenerGuard` (the owner, later that day). the host's land capture is sent and kept (2026-12-06, fea56e1): S-fortcapture-owner run 6 (the owner's save, mid-capture; the rig kills the officer, opens the war room, kills the Commander) K0, K1, KS, K3 True, 0 crash contexts, FAIL on L only: the capture's world map pauses the host ~8 s and the guest's presence stream stops for over 5 s (see Open). The partner's copy has no fort manager yet (its own save's state), so the capture is kept and applied when a census there sees the fort hostile: that late apply is not staged live (it cannot be on the owner's save: with its defences down neither copy has a fort manager until the Commander dies, S-fortcapture-owner run 1, so the guest never sees the fort hostile; staging needs the guest on a save with that fort intact, a second save S-link does not support yet), and the partner's save is still decided by its own chain (`design/forts.md` s7) |
| the partner's body holds an idle pose while its game is paused (map, menu) | `PuppetPauseIdle=1` | S-pause run 2 PASS 2026-12-07 (3/3 map pauses on the ground held an idle pose within 1 s, back within 2 s; control arm 0 PASS); kit inis set 1 (`polish-2026-12-07.md`) |
| the partner's worn weapons (sword, pistols on the body) | `PuppetGear=2` (1: the loadout as worn at clone time, S-gear PASS) | S-gear2 run 71 PASS (the stream, by poking the source); S-gear-fight run 2 PASS (2026-12-06: the engine's own hide/unhide of all five worn weapons crossed 10/10 within 1 s; `gear-fight-2026-12-06.md`). A real draw or sheath has not been seen yet (pad X gave none) |
| the partner's ship in its water, with its sails | `PeerShipWater`, `PeerShipSails` | S-sea-aboard run 6 PASS (10 min); 30 min soak FAIL: deck slip 1 % within 100 m, 9-78 % beyond 300 m (engine LOD) |
| stand on the partner's ship while it sails | `WalkPartnerShip=1` (needs `PeerShip`) | S-board-ghost run 1 PASS on the merged build: held 118/118 samples, deviation p95 1.67 m, max 1.72 m (bar 2.0 m) while the ghost sailed 463 m at 8.3 m/s; left 19.3 m off (`design/walk-partner-ship.md`) |
| your assassination plays the guard's paired death on the partner's screen | `AssassinPair=1` (needs `Guards=2`) | S-assassin run 6 PASS (`combat3e-2026-12-01.md`), PASS on the merged build d515881 (Ma 2/2, Mb 0.141 s). On the review fixes: a guest crash on a freed target (fixed 5a19901, the wrappers need live bodies), then INVALID (the rig found no ground near the target), then PASS on 223820c (Ma 2/2, Mb 0.093 s, 0 crash contexts) |
| the same death variant on both screens | `AssassinPairExact=1` (needs `AssassinPair`) | M3 PASS 2026-12-07 (2 of 2 valid S-assassin runs Ma 2/2 with the killer copy's params; `fixes-2026-12-07.md`). One PC |
| the partner's health, dead and loading state | `PlayerStatus=1` | S1 PASS 2026-12-07 (11/11 status lines matched the sender, 8 life changes crossed). Logged and kept for other modules; nothing shown yet |
| story mission and objective changes compared across copies | `MissionObserve=1` | S1 / S2 PASS 2026-12-07: the same mission id and the same 70 objective ids on both copies of one save, 77/77 changes crossed as events. A measurement: nothing is applied (`design/quest-world-status.md`) |
| the guest plays on the host's save (loads it at start, its saves write it) | `SaveFollow=1` (`SaveFollowWaitSec=120`) | SV2 PASS 2026-12-07 (one PC, a guest on a different disk save loaded the host's, empty slots untouched); SV3 (join 40-50 s after start, as F8 at the title): see `evidence/fixes-2026-12-07.md`. The game reads the slots once ~3 s after start, so the guest joins at the title within the wait. Two PCs unverified |
| melee hit blood and sound on the partner's screen | `HitFx=1` | **FX and sound on a player target work** (P4 run 5 PASS 2026-12-07: 3/3 replays fx 1, sound 1, set 1, the sound from the replica attacker's own worn sword; attacker FX 3/3; `polish-2026-12-07.md`). Earlier: The FX check passed for the first time (2026-12-06, play79 9fbfffa1: 3/3 replays made an FX instance, paired within 0.3 s; `hitfx-2026-12-06.md`): the replay now makes the calls native SpawnBlood makes (earlier it made only the target-getter call, whose resource is empty natively too). Open: the attacker's own FX is empty on the partner's replica (0/3); no hit sound (the replica attacker has no weapon, so no sound set) |
| one wanted level for the pair | `SharedNotoriety=1` | land: S-notoriety arm 1 PASS on the merged build (leader commands 4/4, each follower matched in 0.22-0.27 s); control arm 0 PASS (with the module off, neither copy followed a raise in 6 s). naval: S-notoriety -Kind naval arm 1 PASS (2026-12-06, the owner's save at sea: 4/4 follows in 0.19-0.23 s, holds 4/4 and 0/0), control arm 0 PASS (`design/shared-notoriety.md`) |
| fast travel together | `TravelFollow=1` / `2`, `TravelKey` | S-travel PASS on the merged build (F1-F3, K0-K2, B1-B3, 0 crash contexts); run 1 FAIL K2 (`travel-2026-12-01.md`) |
| plunder for both players (sink drops and capture plunder) | `SharedRewards=1` (needs `Naval`) | S-rewards run 3 PASS (223820c with `PropCacheGuard=1`): 5/5 sinks with a ghost hit and a host hit passed the engine's drop gates and rolled, 5/5 without a host hit stayed shut; plunders 15/15 decisions each way, every grant landed +count, 30/30 duplicates dropped. Run 1 FAIL (the guest's AI hulls keep their own max; a grant lands after the give: fix e6ca339), run 2 FAIL (guest crash 0x00539D6E). The real boarding-capture plunder (S-capture, `polish-2026-12-07.md`): the tap fired and relayed in 3/3 runs, every item with a count was granted on the guest in runs 2-3 and 5 of 6 landed (the 6th: type 56 is crew and the guest held 20 of 20, the engine's own cap: ActionSavePirates `sub_1B49500` grants only while count `sub_19DB9B0(56)` < max `sub_19DB9F0(56)`; the log now says "at the engine's max", S-capture run 8 PASS); **the host crashed after the capture in runs 2 and 3** (0x00F8F34A, then 0x005BC9F8, both in the spawning system; second one unresolved); runs 7-10 (eea2b54 / b6b1b1d, both guards set by the rig) had 0 crash contexts on either copy and the guards never fired (CF series B 3/3 PASS, 2026-12-08): the crash did not reproduce, cause UNVERIFIED; the guards stay default 0 |
| a chest opened, a sea shanty or an animus fragment taken by one player is opened / taken on the partner's copy too, both get the reward | `SharedCollect=1` (probe: `[Log] CollectProbe`) | S-collect arm 1 runs 4, 5, 6 PASS 2026-12-07 (run 3 re-judged PASS; one PC): the host's open relayed in 311-325 ms, the guest's chest ran the engine's own opened state (lid, ItemCollected, reward), both inventories +reals (per-copy rolls, not equal amounts), no echo, 0 crash contexts; arm 0 run 2 PASS (N0: no open on the guest with it off). Identity = the chest entity's position (GetObjectID differs per copy). Shanty page: run 6 PASS (C5: applied 3.8 ms after the host's take, the guest's page ran the same collect path; pages add no item). Animus fragment (GcLCollectableSpawned): run 11 PASS 2026-12-08 (C5: applied 7.8 ms after the host's take; the guest's fragment ran the same path, ItemCollected then Collected; identity = its spec point, the apply waits for the receiver's own entity; fragments add no item). Dominoes, supply drops: not yet (`evidence/collect-2026-12-07.md`). Two PCs unverified |
| PvP: the two Jackdaws damage each other | `PvpShips=1` | default since 2026-12-08 (the owner). With every other default on: S-pvp-fire run 3 FAIL on RF1 only (the host's broadsides put 2 hits on the ghost, bar 3; all 9 landed hits synced both ways, 0 crash contexts). S-sea-pvp run 1 PASS (12/12, mirror 465/471); real cannon fire: S-pvp-fire run 2 PASS (2026-12-06: the host's real broadside hits 3/3 applied on the guest's own ship, hull lowered 3/3; the guest's 5/5 on the host; `pvp-fire-2026-12-06.md`, judge amended after run 1) |
| the partner on the HUD, minimap and world map | `PartnerMarker=1` | S-marker run 1 PASS; seen (marker look 3: a blue ring with the distance, e.g. "60 m") |
| go to the partner (a key) | `RegroupKey=117` (F6) | on foot: S-regroup run 2 PASS (7/7 moves 1.2 m beside the partner, held); at your wheel at sea: your Jackdaw goes 80 m beside the partner's ship (S-regroup-sea run 3 PASS: 3/3 from 467-695 m, arrived 82-95 m beside, held). A real F6 (OS keyboard input to the foreground window, no test pilot) works at sea: `regroup-key-2026-12-06.md` run 1 PASS (3/3 guest moves from 342-523 m to 80 m, 1/1 host move, the window behind moved none); on foot not re-run with a real key |
| the partner's broadsides fired by its ship on your screen | `PeerShipFire=1` (needs `PeerShip`) | S-shipfire run 3 PASS (captured 20/20 and relayed 20/20 each way, the ghosts fired 20/20 and 19/20; runs 1-2 FAIL on drift and a stuck menu; run 4 FAIL after the host's own test broadside angered an AI brig that sank it, every miss after the sink). The ghost's broadside makes projectile entities (Visual, Visual, VisualTrail, FX) 24-43 m from the ghost on the partner's copy (2026-12-06, entity scan); a frame of the cannonballs and smoke is still not taken |
| crash guards | `SightOwnerRecheck=1` (0x006F5F7E), `ActionNullGuard=1` | default since 2026-12-08 (CF series B 3/3 crash-free with both on; the original crash's cause is UNVERIFIED). ActionNullGuard's hits were not crashes avoided: mode 1 also skips nodes that would not crash (IDA 2026-12-09); since 644a3be both modes log `wouldCrash` by state, and the first runs read hits=6, wouldCrash=0. Mode 2 (only would-crash nodes) is built, UNVERIFIED (`actguard-2026-12-09.md`). Guard census of 84 logs: NavNullGuard 0 hits, DeadListenerGuard 0 |
| a paused copy keeps sending a paused record | `PauseBeat=1` | default since 2026-12-08. Pause probe run 3 PASS (5/5 pauses seen within 0.5 s, ends within 0.11 s). Consumer: S-link L6 excuses a stall inside the other copy's logged pause (`tools/link_l6_reload.py` amendment 2, self-test PASS); the puppet already holds idle on silence |
| the guest's clock follows the host's; Radmin / VPN join codes | `[Net] JoinerClock=1`, `VpnCode=1` | default since 2026-12-08. S-clock arm F PASS (skewed guest clock, one PC); two-machine not re-run |
| the ghost rebuilt after a fast travel at sea with no AI traffic | `ShipReserveWorld=1` | default since 2026-12-08. S-reserve run 2 PASS (6/6 reserve-only builds through 3 travels); a change of World still needs live traffic |
| the EOS bridge keeps its 1 ms timer while the game is minimized (Windows 11 timer throttling) | `[Net] EosTimerOptOut=1` | default since 2026-12-10: S-timer arm 1 PASS (both copies minimized 120 s: bridge loops over 10 ms 0 of 166k, joiner clock p95 31 us, S-link L1-L6 PASS, 0 crashes); arm 0 control 0.42 / 0.65 and 3427 us (`timer-2026-12-10.md`) |
| faster bodies for the partner's guards (one build at a time, 200 ms apart instead of v1's 1.5 s) | `[Coop] SpawnGapMs=200` | default since 2026-12-10: S-wave run 4 PASS (20-guard wave, 15th body +3.0 s, S-link L1-L6), run 3 control at 1500: +21.2 s (`eos-core.md`). Two machines: E4 run 2 |
| crew stay on their ship's deck on the other copy (pose in the ship's frame) | `[Coop] CrewDeck=1` | default since 2026-12-11: S-crewdeck arm 1 run 7 PASS (K1 0.9973 on deck, K2 p95 0.153 m ship-local, 74k pairs, 0 crashes); arm 0 control FAIL (K1 0.9267, K2 5.18 m) (`design/parity.md`). Runs 5-6 INVALID on the rig's map route |
| the partner's guards are not doubled when one copy's guard session starts after the other's announces | `[Coop] OwnJoinResync=1` | default since 2026-12-10: S-join arm 1 PASS (late copy allocated 0 NetIds, replica40 20), arm 0 control: 20 duplicates (`join-2026-12-09.md`) |

2026-12-08, the owner: "i want this to be our core. Free of Radmin, free of all that". **The connection is Epic Online
Services** (`docs/v2/design/eos-core.md`): `[Net] Transport=eos` by default. The launcher has a server browser (Browse:
pick a listed game; Host: name, listed or private, 2-4 players; Join by code: 6 characters). The game talks to a 64-bit
bridge (`eos\eos_bridge.exe`, the EOS SDK has no 32-bit build) on 127.0.0.1; the bridge does the lobby, NAT
punch-through, and Epic's relay when no direct path exists. No port forwarding, VPN or Epic account (device-ID login).
Without the eos folder the ASI falls back to the direct udp link. Verified on one PC: E1 bridge (allow) PASS, E2 S-link
over EOS (allow) PASS (run 5, 68e2b26 era: clock p95 63 us, 0 drops, rtt 1.8 ms), E3 launcher PASS. 2026-12-08: the
bridge forwards on arrival (was a 1 ms poll + a Tick later: +566 us one-way bias) and PeerClock is a detrended median (was
a min-rtt pick; p95 on relay-like jitter 1150 -> 639 us in the unit tests). Relays forced: E2 run 6 PASS (clock p95 1650
us, 0 drops); FAIL on record: E1 (loss 2-6.5 % at 3.5x the game's load), E2 run 3 (clock 2013 us), E2 run 4 (3 recovered
drops each side, unattributed; clock 2059 us). On a relayed link the clock error is half the route's asymmetry (K1: 0.1
to 1.4 ms per session), which no two-way timing can remove. Not run: two machines (E4).

## Built, default off (turn on in the ini)
| feature | key | state |
|---|---|---|
| boot straight into the save, no hand needed (the Release ASI) | `[Boot] AutoContinue=1` (default 0 from 2026-12-07, the owner: choose the save at the menu) | S-release run 8 PASS; on the merged build PASS (d515881), FAIL after review fix E10 (an idle XInput pad 0 stood the boot pad down), PASS again on the fix 223820c (the real pad takes over on its first input) |
| crash guard: a ghost or replay ship's spec freed under its live request | `OwnedSpecRedirect=1` (0x00F8F34A) | built 19e146d; not exercised live (S-capture run 3 had no spec deaths) |
| 3 or 4 players (the host relays between guests) | `Players=3` / `4` | S-three PASS 3 times (run 1 `npeers-2026-12-01.md`; merged build twice: joiners self 1 and 2, downs 0/0/0). Four copies (2026-12-06, `S-three -Players 4`): run 2 every N = 4 check true (roster, relay, 0 drops, each copy sees its three partners, clock p95 <= 21 us) but FAIL on S-boot B4: the fourth copy ran ~10 Hz on this one PC (run 1 on the sea save: one 0.86 s host frame stall dropped every link once) |
| the partner's body on its deck | `PeerShipDeck` | S-sea-aboard run 6 PASS (10 min); 30 min soak FAIL: deck slip 1 % within 100 m, 9-78 % beyond 300 m (engine LOD); S-reserve run 2 D 0.82 |
| crash fix: our guard deaths / takes wait for the engine's AI fight coordinator updates (E4 run 1's boarding crash 0x009FF6B0) | `CoordGate=1` | CG run 4 PASS 2026-12-09 (S-kills-own, all four kill cases, 0 crash contexts, gate on in both copies, 0 waits): no harm to kills on one PC. The race never overlapped on one PC, so the fix itself is for E4 run 2 (its kit sets 1). `eos-core.md` |
| the clock median over the fastest quarter of samples (one PC: a frame wait biased the joiner offset ~3.6 ms for ~2 min) | `[Net] ClockLowRtt=1` | unit tests (frame wait p95 4940 -> 1772 us, no regression); verdict 1 PASS, no harm only (4 runs, pooled p95 46 vs 63 us; no run had the bias); S-link with it PASS. The E4 kit sets 1 (`clock-2026-12-09.md`) |
| a killed replica plays its owner's death and holds it | `ReplicaDie=2` | RD runs 1-2 PASS 2026-12-09 (7 of 8 held). Off: it was on in E4 run 1's boarding crash, whose fix (CoordGate) is field-unverified (`flags-2026-12-09.md`) |
| a replica guard gets a body of its own fight type | `FighterType=1` | FT run 1 PASS 2026-12-09 (13/13 matches, all on the guest; the host side not exercised) |
| the direct udp link (`Transport=udp`): join by IP code, UPnP / STUN host, F7 copy / F8 join | `[Net] Transport=udp`, `Mode=host|join`, `JoinCode`, `Upnp`, `StunServer` | unit tests and a loopback harness; not run on a real router or two machines |

## Open
- E4 run 2 (two machines): the field check of CoordGate and SpawnGapMs; relay loss under game load and sub-second relay
  silences are still unmeasured on two machines.
- S-link L4 on one PC: 2 of 6 runs on 2026-12-09 failed at a steady ~3.7 ms joiner offset for ~2 min (the samples'
  median sat there), then fell to ~0.05 ms. **Cause found 2026-12-10**: a minimized (or, while booting, covered) game
  copy loses Windows 11's 1 ms timer and so does its EOS bridge (pump wait ~15.6 ms). `EosTimerOptOut=1` (default since
  2026-12-10, S-timer PASS) keeps it; `ClockLowRtt` was a workaround for the same bias (`timer-2026-12-10.md`).
- The partner's gear crashed the host once (0x00758EE2, an unaligned bone matrix read after an outfit and sword change,
  S-timer arm 0): fixed by 79a6fd0, not re-staged (an outfit change during a run).
- The puppet's [ActMatch] counted frames after the partner went silent (E4 run 1 host: 58.7 % read for a live 89.4 %);
  stale frames are skipped since 956bedd.
- Crash 0x00519E66 (S-forts on the merged build, the host): a felled tower's state change told its owner's listeners,
  and one was a guard replica body the engine had freed 9 s before; our hit-watch detour's original read its component
  list. The replica churn behind it is not new (S-forts run 6: 84 replica builds, 269 freed by the engine).
  `DeadListenerGuard` skips a listener whose vtable is not in the exe or whose component list is gone.
- A copy paused by the world map or a menu stops its stream. Since 2026-12-08 it sends a paused record from the net
  thread on the engine's own loop counter (`PauseBeat`, on), and since 2026-12-09 S-link L6 excuses a stall inside such
  a pause (a hang sends no beat and stays a stall). Not yet seen in a judged run.
- The guest's bound AI hulls keep their own max hull (S-rewards run 1: 10.0 where the host's is 350.0): fixed behind
  `NavalMaxMirror=1`, on by default since 2026-12-06 (see the table).
- Crash 0x00539D6E (three times: S-sea-aboard run 5, S-board run 2, S-rewards run 2, each on the guest right after a
  replay-built hull; the replay is on by default): an NPC prop release using a cached component. S-ship-remove could not decide the crew hypothesis (its probe
  does not see crews); `PropCacheGuard` re-resolves that cache and is on by default (no crash with it on: the defaults
  soak, 55 min; S-rewards run 3). That the cache is the fault is UNVERIFIED.
- Crash 0x01A64ADA (S-sea-aboard run 1, S-ship-remove arm 0): a ship's navigation handler before its navigation step;
  `NavNullGuard` returns the handler's own skip result (has not fired in a soak yet).
- Crash 0x00520FFC (soak run 4): the partner's body built 2 km away lost its component list; fixed in 12715fd (body kept
  within 800 m, a body with no component list forgotten). Not seen since: soak runs 5-8 ran with 12715fd (run 5 crashed
  elsewhere, 0x0052111C, fixed in 2ae74ca; runs 6-8: 0 crash contexts in 55 min each). The same 2 km set-up was not
  re-staged.
- The partner's body far from the ghost's deck (engine LOD), the wheel's spin, the ghost's range limit (~975 m), the
  body's range (800 m, 12715fd).
- Defaults soak: S-sea-defaults run 10 PASS (2026-12-06, 55 min, 0 crashes, every check; all 14 default-on sea / world
  keys read at default). Reported: 1 of 2 host cripple / sink events shown on the guest within 2 s.
  Regression runs on 8ad1b2c (2026-12-08, `polish-2026-12-07.md`): run 11 FAIL F/R (the rig's map route: OCR 7/1 misread,
  the host's map not opening; fixed in tools/sea_route.ps1, UNVERIFIED live), run 12 FAIL R only (the host's Jackdaw sunk
  by three AI ships while the rig held the wheel; after the respawn and a travel no live AI ship spec existed for 5.5 min, so
  no ghost on the host). Every mod check passed in both, 0 crash contexts. Fixed behind `[Coop] ShipReserveWorld` (default 0):
  a fast travel at sea keeps the World and its naval manager (it passes through the loading World), so the reserve is
  kept while its manager is listed and used while that is the current World's; S-reserve run 2 PASS (6/6 reserve-only
  builds, the reserve through 3 travels, 0 crash contexts). A change of World (Havana -> sea) still needs live traffic.
- The built flags of 2026-12-06 (`flags-2026-12-06.md`, reruns `flags-2026-12-09.md`):
  - `PuppetOverlay`: S-aim run 3 PASS (releases 6/6 empty within 31-79 ms, control 0/6); default 1.
  - `ReplicaDie=2`, `FighterType`: PASS (see the table); default 0.
  - `SmokeSync`: S-smoke run 4 PASS (2/3 guest throws daze the host's guard within 3 s; the control saw 3 throws and
    no daze) on amendment 3 (host keeps the group; the control's watch on); default 1. Runs 1-2 failed on the daze watch
    reading the wrong body (fixed 994c22e); run 3's control was blind (`smoke-2026-12-09.md`).
  - `PuppetBlendLerp`: UNVERIFIED (no measure: the aim blends did not move).
  - `PuppetNav`: FAIL on S-combat-own C6R (one 11.6 m sample; it failed the same way once without the flag). The nav
    service ran (6690 ticks per copy).
- The land capture of a fort: mapped statically (`docs/v2/design/forts.md` s6): no engine capture call and no commander
  concept in the exe; the capture is the fort's data. `FortCapture` mirrors the engine's own test of a captured fort
  (its towers spare the player). The map icon, guards' faction and save follow only through the partner's own data
  chain (UNVERIFIED that the kill sync carries the commander's death).
- Two-machine run 1 (2026-12-06, Radmin): FAIL (K1 P1 P2 A1). The guest PC's clock read 232833 s ahead of the host's
  and its host time froze, so it never built the host's body. Fix `[Net] JoinerClock=1` (8cb80b0, clock in
  `v2/net/hostclock.h` 217fb89): offline tests replay run 1 (2758 checks pass); S-clock on one PC with the guest's clock
  skewed: control reproduces run 1, the fix passes every pre-registered check (1.8 min, cut by the owner). Code default 0;
  1 in both kit tests' inis (kit 217fb89). The host now logs a join code per adapter (Radmin etc.).
- The two-machine run: kit d54a375 (ASI f6ff45bd; session 1 the release settings, session 2 every feature on) handed to
  the owner 2026-12-06, its local dry run stopped by the owner (`docs/v2/evidence/two-machine.md`).

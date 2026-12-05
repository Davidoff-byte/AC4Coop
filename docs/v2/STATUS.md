# AC4Coop v2: status (2026-12-05)

Branch `rewrite/v2` (fork). The v2 ASI is `bin\v2\Release\AC4Coop.asi` (from `v2\AC4Coop2.vcxproj`); DevTools builds
add the test pilot and the `[Dev]` keys. Settings: `v2\AC4Coop.ini` (every key documented in `v2\core\config.cpp`; a
missing key takes the code default). Design: `docs/v2/ARCHITECTURE.md`, `docs/v2/design/`. Evidence: `docs/v2/evidence/`.

"Verified" means a pre-registered scenario passed (two copies on one PC, the Havana boot save) unless stated. Nothing
here has run on two machines yet.

## On by default
| feature | keys | verified by |
|---|---|---|
| link (UDP, host / join / manual), clock, reliable events | `[Net] Mode` | S-link, unit tests 2647/2647 |
| the partner's body (stream, puppet, animation) | `Avatar=2` | S-foot (`foot-2026-11-28.md`) |
| guards by ownership, combat, kills both ways, stealth hand-over | `Guards=2`, `OwnCombat`, `OwnConflict`, `ReplicaAliasKeep`, `ReplicaHold`, `OwnRebody`, `ReplicaBlind`, `OwnNear`, `ReplicaSpawn`, `GuardKeyBind` | S-handover, S-combat-own, S-kills-own, S-stealth, S-shipped (`shipped-2026-11-29.md`) |
| the host's AI ships on the guest (binding, replay, smooth drive) | `AiShips`, `ShipReplay`, `BuildLock` | S-sea-ai runs 18 / 28 (`sea-ai-2026-11-30.md`) |
| the guest declines its own naval traffic in the shared area | `GuestShipTraffic=0` | v1 T1 |
| boot straight into the save, no hand needed (the Release ASI) | `[Boot] AutoContinue=1` | S-release run 7 PASS (the boot pad answers XInput pad 0 from start-up to the save choice) |
| the partner's Jackdaw (ghost ship) | `PeerShip=1`, `ShipReplaySettleMs=15000` | default since 2026-12-05 (the owner's call: defaults soak runs 7-8 between them passed every check, 0 crashes in 110 min). S-sea-ghost, S-ghost-build PASS. The engine unspawns the ghost at ~975 m |
| naval combat by ownership (AI ships' hulls, cripple, sink, AI hits on players) | `Naval=1` | default since 2026-12-05. S-naval run 4 PASS; soak N1-N3 / N5 PASS. An AI ship's hit on a partner's ghost is relayed only if that partner hit that ship within 180 s |
| AI ships ignore the partner's Jackdaw | `GhostNeutral=1` | default since 2026-12-05. S-ghostneutral run 6 PASS (13.9 -> 0.00 AI hits/min); soak run 7: 0 hits in 55 min (run 6 without it: 220, and the host sank). The AI target filter `sub_1232260` refuses the ghost |
| boarding crosses copies | `Boarding=1` | default since 2026-12-05. S-board run 3 PASS (a plumbing test: a real boarding with prompt, fight and capture menu is untested) |
| weather and time of day follow the host | `WorldWeather=1`, `WorldTime=1` | default since 2026-12-05. Soak W 0.98-0.99, T2 482-495 of ~490; S-world run 1 PASS |
| crash guards | `NavNullGuard=1` (0x01A64ADA) | default since 2026-12-05 (in the soaks; has not fired yet). `PropCacheGuard` stays 0 (not in D1) |

## Built, default off (turn on in `[Coop]`)
| feature | key | state |
|---|---|---|
| the partner on its deck, its water, its sails | `PeerShipDeck`, `PeerShipWater`, `PeerShipSails` | S-sea-aboard run 6 PASS (10 min); 30 min soak FAIL: deck slip 1 % within 100 m, 9-78 % beyond 300 m (engine LOD) |
| PvP: the two Jackdaws damage each other | `PvpShips=1` | S-sea-pvp run 1 PASS (12/12, mirror 465/471); real cannon fire untested |
| crash guard | `PropCacheGuard=1` (0x00539D6E) | in the defaults soaks (80 releases without harm); not in D1 |
| the partner on the HUD, minimap and world map | `PartnerMarker=1` | S-marker run 1 PASS; seen (marker look 3: a blue ring with the distance, e.g. "60 m") |
| go to the partner (a key) | `RegroupKey=117` (F6) | on foot: S-regroup run 2 PASS (7/7 moves 1.2 m beside the partner, held); at your wheel at sea: your Jackdaw goes 80 m beside the partner's ship (S-regroup-sea run 3 PASS: 3/3 from 467-695 m, arrived 82-95 m beside, held). The key itself is UNVERIFIED (the rig presses through the test pilot) |
| the partner's ghost wears the partner's sails, figurehead, wheel and upgrade parts | `PeerShipLook=1` (needs `PeerShip`) | built (cd624da); S-appearance pre-registered, RESULT_PENDING. RE: `docs/v2/design/ghost-appearance.md` (the ghost was built with no RowSelector: `sub_469CC0` clears `params+0x14`) |
| the partner's broadsides fired by its ship on your screen | `PeerShipFire=1` (needs `PeerShip`) | S-shipfire run 3 PASS (captured 20/20 and relayed 20/20 each way, the ghosts fired 20/20 and 19/20; runs 1-2 FAIL on drift and a stuck menu). Not seen yet: the cannonballs and smoke |
| fort tower hits cross copies | `Forts=1` (needs `PeerShip`) | S-forts run 6 PASS (2026-12-01: 78/78 hits replayed, the 7 normal towers fell on both copies with equal health, the fort left the world on both 0.1 s apart); runs 1-5 FAIL / INVALID on the rig (a guest crash in the 0x009FF6B3 family, a ghost-based test gate, drift, the engine's end state, a harness race). The fort at (-6452.6, 797.0) (`docs/v2/design/forts.md`, `docs/v2/evidence/forts-2026-12-01.md`) |
| a fort captured on one copy is captured on the other | `FortCapture=1` (needs `Forts`) | built, not verified: S-fortcapture runs 1-2 could not stage a capture (a teleport of the player onto the fort's ground reloads the world, 2/2); needs a person to land and take a fort with both copies running |
| join by code, UPnP / STUN host, F7 copy / F8 join | `[Net] Mode=host|join`, `JoinCode`, `Upnp`, `StunServer` | unit tests and a loopback harness; not run on a real router or two machines |

## Open
- Crash 0x00539D6E (twice: S-sea-aboard run 5 and S-board run 2, both on the guest with a replay-built hull at slot
  00800007): an NPC prop release using a cached component. S-ship-remove could not decide the crew hypothesis (its probe
  does not see crews); `PropCacheGuard` re-resolves that cache (in the defaults soak, no crash in 55 min).
- Crash 0x01A64ADA (S-sea-aboard run 1, S-ship-remove arm 0): a ship's navigation handler before its navigation step;
  `NavNullGuard` returns the handler's own skip result (has not fired in a soak yet).
- Crash 0x00520FFC (soak run 4): the partner's body built 2 km away lost its component list; fixed in 12715fd (body kept within 800 m, a body with no component list forgotten), not yet re-run.
- The partner's body far from the ghost's deck (engine LOD), the wheel's spin, the ghost's range limit (~975 m), the body's range (800 m, 12715fd).
- No defaults soak has passed as a whole. The sea and world flags became defaults on the owner's call (runs 7-8 passed
  every check between them). The rig's remaining weak spots are map-OCR travels and coast steering (amendments 11-12,
  not yet exercised in a full run).
- Not run with the new defaults: S-shipped (the on-foot stack). S-release runs with them before the package.
- The land capture of a fort: mapped statically (`docs/v2/design/forts.md` s6): no engine capture call and no commander concept in the exe; the capture is the fort's data. `FortCapture` mirrors the engine's own test of a captured fort (its towers spare the player). The map icon, guards' faction and save follow only through the partner's own data chain (UNVERIFIED that the kill sync carries the commander's death).
- The two-machine run.

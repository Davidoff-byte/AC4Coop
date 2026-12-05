# AC4Coop v2: status (2026-12-01, updated 11:40)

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

## Built, default off (turn on in `[Coop]`)
| feature | key | state |
|---|---|---|
| the partner's Jackdaw (ghost ship) | `PeerShip=1` (+ `ShipReplaySettleMs=15000`) | S-sea-ghost, S-ghost-build PASS; the defaults soak (S-sea-defaults) runs 1-4 FAIL (rig travels and range in 1-3; run 4 found the crash and the AI-hit bug below, both fixed in 12715fd); run 5 pending. The engine unspawns the ghost at ~975 m (its spawning request) |
| the partner on its deck, its water, its sails | `PeerShipDeck`, `PeerShipWater`, `PeerShipSails` | S-sea-aboard run 6 PASS (10 min); 30 min soak FAIL: deck slip 1 % within 100 m, 9-78 % beyond 300 m (engine LOD) |
| weather follows the host | `WorldWeather=1` | soak W PASS (290 of 291 lines) |
| time of day follows the host | `WorldTime=1` | S-world run 1 PASS (13/13 jumps, 74/74 held) |
| PvP: the two Jackdaws damage each other | `PvpShips=1` | S-sea-pvp run 1 PASS (12/12, mirror 465/471); real cannon fire untested |
| naval combat by ownership (AI ships' hulls, cripple, sink, AI hits on players) | `Naval=1` (needs `PeerShip`) | S-naval run 4 PASS (relay 15/15, mirror 418/427, 3/3 sinks shown, AI hits 23/23) after runs 1-3 FAIL (each fixed). Since 12715fd an AI ship's hit on a partner's ghost is relayed only if that partner hit that ship within 180 s (soak run 4: the host's AI fired at the guest's ghost unprovoked and sank the guest); AI ships still visibly fire at the ghost on the host's screen |
| boarding crosses copies | `Boarding=1` (needs `Naval`) | S-board run 3 PASS (start 25 ms, the host holds its ship, outcome applied in 10 ms); a plumbing test: a real boarding (prompt, fight, capture menu) is untested |
| crash guards | `NavNullGuard=1` (0x01A64ADA), `PropCacheGuard=1` (0x00539D6E) | built; in the defaults soak (PropCacheGuard took 80 releases without harm; NavNullGuard has not fired yet) |
| the partner on the HUD, minimap and world map | `PartnerMarker=1` | S-marker run 1 PASS; seen (marker look 3: a blue ring with the distance, e.g. "60 m") |
| go to the partner (a key) | `RegroupKey=117` (F6) | on foot: S-regroup run 2 PASS (7/7 moves 1.2 m beside the partner, held); at your wheel at sea: your Jackdaw goes 80 m beside the partner's ship (S-regroup-sea run 3 PASS: 3/3 from 467-695 m, arrived 82-95 m beside, held). The key itself is UNVERIFIED (the rig presses through the test pilot) |
| the partner's broadsides fired by its ship on your screen | `PeerShipFire=1` (needs `PeerShip`) | S-shipfire run 3 PASS (captured 20/20 and relayed 20/20 each way, the ghosts fired 20/20 and 19/20; runs 1-2 FAIL on drift and a stuck menu). Not seen yet: the cannonballs and smoke |
| fort tower hits cross copies | `Forts=1` (needs `PeerShip`) | built, not run (no fort reachable by the test rig) |
| join by code, UPnP / STUN host, F7 copy / F8 join | `[Net] Mode=host|join`, `JoinCode`, `Upnp`, `StunServer` | unit tests and a loopback harness; not run on a real router or two machines |

## Open
- Crash 0x00539D6E (twice: S-sea-aboard run 5 and S-board run 2, both on the guest with a replay-built hull at slot
  00800007): an NPC prop release using a cached component. S-ship-remove could not decide the crew hypothesis (its probe
  does not see crews); `PropCacheGuard` re-resolves that cache (in the defaults soak, no crash in 55 min).
- Crash 0x01A64ADA (S-sea-aboard run 1, S-ship-remove arm 0): a ship's navigation handler before its navigation step;
  `NavNullGuard` returns the handler's own skip result (has not fired in a soak yet).
- Crash 0x00520FFC (soak run 4): the partner's body built 2 km away lost its component list; fixed in 12715fd (body kept within 800 m, a body with no component list forgotten), not yet re-run.
- The partner's body far from the ghost's deck (engine LOD), the wheel's spin, the ghost's range limit (~975 m), the body's range (800 m, 12715fd).
- AI ships fire at the partner's ghost on the host's screen. Since 12715fd no damage is relayed unless the partner hit them, but their shots still hit the host's own ship when it sails beside the ghost (soak run 6: the host sank at 1081 s and was off the sea for 19 min, which also failed P1). Not faction (S-faction run 1: same faction, same EnemyOf for both ships), not the player-ship byte (S-ghostflag run 1: 17.0 -> 14.5 hits/min). Not EnemyOf or the targeted fire order either (S-ghostneutral run 3). Found (S-ghoststealth run 1's probe + IDA): the AI target picker `sub_12323D0` holds the ghost at GcLShip +0x544 after its filter `sub_1232260` rated it hostile through a separate faction component. `GhostNeutral=1` now refuses the ghost in that filter (b64cbe8). S-ghostneutral run 4: AI hits on the ghost 16.3 -> 0.00/min, host hull untouched; the run failed only on L6 (game menus the rig left open 20-30 s). **S-ghostneutral run 6 PASS**: 13.9 -> 0.00 AI hits/min on the ghost (runs 4-5: 16.3 -> 0.00 and 5.57 -> 0.47, failed only on rig stalls). Soak run 7 with `GhostNeutral=1`: 0 AI hits on a ghost in 55 min, every check PASS except F and R (the host's fast travel never started: its frames stopped for ~2 min); amendment 11 retries such a travel. Soak run 8: F and R PASS, every check PASS except P1 and N5 (the rig sailed the host into Havana's harbour and its world reloaded 1.7 km away); amendment 12 keeps the ships off the coast, run 9 next.
- The land capture of a fort (commander, flag): not mapped.
- The two-machine run.

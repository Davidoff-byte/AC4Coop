# AC4Coop v2: status (2026-12-01)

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

## Built, default off (turn on in `[Coop]`)
| feature | key | state |
|---|---|---|
| the partner's Jackdaw (ghost ship) | `PeerShip=1` (+ `ShipReplaySettleMs=15000`) | S-sea-ghost, S-ghost-build PASS; S-sea-defaults run 1: present on 1.00 of in-range lines, rebuilt after every travel (the reserve spec); FAIL only on time in range (run 2 pending) |
| the partner on its deck, its water, its sails | `PeerShipDeck`, `PeerShipWater`, `PeerShipSails` | S-sea-aboard run 6 PASS (10 min); 30 min soak FAIL: deck slip 1 % within 100 m, 9-78 % beyond 300 m (engine LOD) |
| weather follows the host | `WorldWeather=1` | soak W PASS (290 of 291 lines) |
| time of day follows the host | `WorldTime=1` | S-world run 1 PASS (13/13 jumps, 74/74 held) |
| PvP: the two Jackdaws damage each other | `PvpShips=1` | S-sea-pvp run 1 PASS (12/12, mirror 465/471); real cannon fire untested |
| naval combat by ownership (AI ships' hulls, cripple, sink, AI hits on players) | `Naval=1` (needs `PeerShip`) | S-naval run 4 PASS (relay 15/15, mirror 418/427, 3/3 sinks shown, AI hits 23/23) after runs 1-3 FAIL (each fixed) |
| boarding crosses copies | `Boarding=1` (needs `Naval`) | S-board run 3 PASS (start 25 ms, the host holds its ship, outcome applied in 10 ms); a plumbing test: a real boarding (prompt, fight, capture menu) is untested |
| crash guards | `NavNullGuard=1` (0x01A64ADA), `PropCacheGuard=1` (0x00539D6E) | built; in the defaults soak (PropCacheGuard took 80 releases without harm; NavNullGuard has not fired yet) |
| the partner on the minimap | `PartnerMarker=1` | S-marker run 1 PASS (the follow icon added on both copies, no failure); the icon not seen on screen yet |
| fort tower hits cross copies | `Forts=1` (needs `PeerShip`) | built, not run (no fort reachable by the test rig) |
| join by code, UPnP / STUN host, F7 copy / F8 join | `[Net] Mode=host|join`, `JoinCode`, `Upnp`, `StunServer` | unit tests and a loopback harness; not run on a real router or two machines |

## Open
- Crash 0x00539D6E (twice: S-sea-aboard run 5 and S-board run 2, both on the guest with a replay-built hull at slot
  00800007): an NPC prop release using a cached component. S-ship-remove could not decide the crew hypothesis (its probe
  does not see crews); `PropCacheGuard` re-resolves that cache (in the defaults soak, no crash in 55 min).
- Crash 0x01A64ADA (S-sea-aboard run 1, S-ship-remove arm 0): a ship's navigation handler before its navigation step;
  `NavNullGuard` returns the handler's own skip result (has not fired in a soak yet).
- The partner's body far from the ghost's deck (engine LOD), the wheel's spin, the ghost's range limit (~1.15 km).
- The land capture of a fort (commander, flag): not mapped.
- The two-machine run.

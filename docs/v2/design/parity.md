# Parity: what "perfect sync" means, as numbers (pre-registered 2026-12-10)

The owner, 2026-12-10: "i want the sync to literally be perfect. Same ships, same enemies, same npcs, same fort states,
synced sails and FX, no duplicate ANYTHING, no falling out ship crew."

"Perfect" is judged by a census, not by eye. Every copy logs what it has; a judge compares the copies. Each goal gets
one bar below. A bar is fixed before the code that should meet it is built; it is never relaxed to pass. Where a bar
cannot be measured yet, it says what is missing.

## The census (DevTools and Release; `[Log] Census=1`, default 0)
Every 2 s, each copy writes one `[Census]` block in host time:
- `ship`  id (host NetId, or local tag), class, template id (when the RE gives one), pos, heading, hull/max, sail state,
  crippled/sinking, bound-to (guest: the host NetId it shows), ours (built by us) / native.
- `npc`   NetId (or `local`), class, pos, role (owner / replica / unpaired), life, on-ship id + ship-local pos (crew).
- `fort`  id, towers alive / total, tower health list, captured, faction.
- `fx`    per ship: shots fired (count), fire-on-deck, mast state (when the RE gives fields).
Shared area: within 300 m of either player (the guest's view of the host's world).

## Bars
| goal | check | PASS when | measured from |
|---|---|---|---|
| same ships | S1 missing | every host ship in the shared area has a hull on the guest within 10 s of entering it and stays (>= 99 % of census rows) | census ship rows, both copies |
| | S2 position | bound hull vs host ship, delay-matched: p95 <= 1.0 m, heading p95 <= 3 deg | census + the existing ship stream |
| | S3 same ship | class and template id equal on 100 % of bound pairs | census |
| no duplicates (ships) | S4 extra | guest hulls in the shared area not bound to a host ship: 0 (outside 10 s after a build or a travel) | census |
| same enemies / NPCs | N1 missing | every host fighter in the shared area has one body on the guest within 5 s (>= 99 % of rows) | census npc rows |
| no duplicates (NPCs) | N2 extra | guest fighters in the shared area with no host NetId: 0 (outside 5 s grace); two bodies for one NetId: 0 | census |
| | N3 position | replica vs owner, delay-matched p95 <= 0.5 m (S-combat-own's A1 measure, generalised) | census + guard stream |
| | N4 life | dead on one copy and alive on the other for > 1 s: 0 | census |
| crew stay aboard | K1 on deck | every crew body (npc with an on-ship id) inside its ship's deck bounds on >= 99.5 % of rows, both copies | census (needs the crew-ship link: `docs/v2/re/ship-crew.md`) |
| | K2 ship-local | crew ship-local pos vs owner's ship-local pos p95 <= 0.5 m | census |
| same fort states | F1 | per fort in the shared area: towers alive, captured, faction equal on both copies within 2 s of a change; tower health within 1 % | census fort rows |
| synced sails | V1 | sail state equal on both copies for every ship in the shared area, within 1 s of a change, >= 99 % of rows (ghost and AI hulls) | census ship rows |
| synced FX | V2 | every broadside fired on the owner copy is fired by that ship on the other copy within 0.5 s (>= 98 %); fire-on-deck / mast state equal within 1 s | census fx + shipfire logs |
| no crash | C | 0 crash contexts | crash files |

A run PASSes when every bar it covers passes. The soak (S-parity, to be written) covers all of them: Havana harbour on
foot (guards, civilians kept local), then at sea (AI traffic, a naval fight, a fort, a boarding, three fast travels).

## Negative controls
Each bar needs a run where it fails on purpose, or it is not shown to measure anything:
S1/S4: `AiShips=0` (the guest's own traffic: extras, missing). N2: `OwnJoinResync=0` with a late join (S-join arm 0: 20
duplicates). K1: the current world-space crew drive, if the owner's report reproduces. F1: `FortCapture=0`. V1: AI hulls
(nothing syncs their sails today). V2: `PeerShipFire=0`.

## Open, from the RE job (2026-12-10, `docs/v2/re/`)
The template id (S3), the crew-ship link (K1, K2), fort fields (F1) and FX fields (V2) wait on the RE reports:
spec-loading, ship-crew, entity-lifecycle, fort-state, ship-visuals, npc-spawning, ship-population, mp-replication,
world-objects.

## Amendment 1 (2026-12-10, after S-crewdeck arm 1 run 1, before run 2)
- Run 1 (arm 0 control: K1 0.892, K2 p95 8.22 m; arm 1: K1 0.903, K2 p95 1.38 m, p50 0.07 m) stays FAIL under v1.
- Cause of most K1 misses in both arms: the partner's Jackdaw ghost does not exist on the guest for ~15-31 s after a
  world reload (the ShipReplaySettleMs guard), while the crew replicas are back at once and stood in the sea.
  CrewDeck now hides such a replica until its ship exists ("replica held").
- K2 resolution: the 1 Hz census paired samples up to 0.5 s apart. v2: 5 Hz census, owner pose interpolated.
- K1 / K2 v2 leave held samples out and report them as H. The ghost's absence after a reload is tracked under S1
  (ship missing), not crew. Bars unchanged (K1 >= 99.5 %, K2 p95 <= 0.5 m).
- Run 2 (4ed2704, judge v2): K1 0.9924, K2 p95 0.214 m (p50 0.054 m), H 256: FAIL (K1, and C: one host crash in
  Entity::SetIsHidden 0x0050EAF9, lock xadd on *(ent+0x68)+4 = 0x80000000: our hide of a replica built just after a
  reload). Fixes before run 3: hide/show only for a body of this world, in the world, with a readable +0x68 record
  (SafeHide, crumb "deck hide"); a held replica stays hidden until it stands on its ship here (<= 10 s, "showLate").
  All 60 K1 misses were at 190-220 s: held replicas shown in the sea when the ghost appeared. Judge unchanged.
- Run 3 (700d559): K1 0.9727, K2 p95 0.497 m, H 195, 0 crashes: FAIL (K1). 357 misses, all at 200-240 s: near claims
  (R-own-3b) moved bodies standing on one player's Jackdaw to the other copy, whose new body of each stood on its own
  Jackdaw (e.g. 0000003E: host ship 0 local y -8..2 z 5.1; guest ship 1 local y 9.9 z 2.85). Fix before run 4:
  the owner refuses every claim on a body that stood on a Jackdaw within 1 s (HoldEngaged, "claimHeld"). Judge unchanged.
- Run 4 (e1313cb): K1 0.9931, K2 p95 0.110 m (p50 0.025), H 85, claimHeld 226 + 586, 0 crashes: FAIL (K1).
  The largest miss (00000044, 50 samples) was a corpse: dead on both copies at 243 s, the owner's corpse kept
  sliding 0.2 m/s in the overlap of the two Jackdaws, the replica's did not.

## Amendment 2 (2026-12-11, after run 4, before run 5): judge v3
- A body known dead on either copy is a corpse, not crew, from its death until a new life of that NetId: its samples
  are counted as D and left out of K1 / K2. Corpse placement is a new item, C1 (corpses lie in the same place), not
  yet judged.
- Re-judged under v3, for discrimination only (none of these is credited):
  - arm 0 control: K1 0.9267, K2 p95 5.18 m, D 536: FAIL.
  - run 3: K1 0.9800, K2 p95 0.443 m: FAIL.
  - run 4: K1 0.9958, K2 p95 0.110 m, D 263: would PASS, but v3 was written after seeing run 4, so it is not credited.
- Run 5 decides arm 1 under v3. Bars unchanged.


## Amendment 3 (2026-12-11, after run 5, before run 6): the rig, not the bars
- Run 5 (DevTools 8A160D02 at 8292bd4, judge v3): **INVALID** (N = 0 pairs; S-link L6 FAIL; 0 crash contexts). The rig's map
  route failed on both copies (map not open, 3 retries for the host), so phase S began at 18:33 with the Jackdaws 438 m
  apart, -Follow never closed them under 180 m, and the 16-min S-link ended at S+330 s. With no ship within replica range
  neither copy built a replica (spawnlib wants 0 / 0; owned replicaNoBody 20 / 20; crewdeck plans 0 / 0). Nothing about
  CrewDeck is shown either way. Logs: `local/crewdeck-arm1-20261211-183949/`.
- Rig changes for run 6 (checks, bars and judge v3 unchanged): S-link -Minutes 24 (was 16), and `sea_aboard_rig.ps1
  -RegroupFar`: with -Follow, while the ships are over 300 m apart the guest takes the regroup action (pilot `regroup`,
  RegroupKey's own action, S-regroup-sea run 3 PASS) at most every 60 s.

## Amendment 4 (2026-12-11, after run 6, before run 7): the rig again
- Run 6 (same build, amendment 3 rig): **INVALID** (N = 0; stopped early at the owner's word, both copies still on the
  Havana dock). The map route failed 3 times on each copy: BACK did not open the map. Minutes later, by hand, the same
  BACK opened it 6 of 6 (0.15 s and 0.4 s taps alike), so the tap length is not the cause; why the map stays shut right
  after the boot is UNVERIFIED. Logs: `local/crewdeck-arm1-20261211-190446/`.
- For run 7 (checks, bars and judge v3 unchanged): the rig retries the route up to 6 times, 20 s apart from the third;
  S-link -Minutes 30.

## Run 7 (2026-12-11, DevTools 8A160D02 at 8292bd4 + amendments 3-4 rig, judge v3): **PASS**
- N 74058 pairs, K1 **0.9973** (bar 0.995), K2 p95 **0.153 m** (bar 0.5 m; p50 0.032 m, max 30.7 m), H 4195 held, D 2212
  corpse samples, C 0 crash contexts. Both copies at sea on the first route try (25 m apart on arrival); the rig's
  -RegroupFar pressed the guest's regroup when they drifted past 300 m. S-link L6 FAIL (not a CrewDeck check).
  Fix path ran: crewdeck plans 67k / 152k at S+530 s. Logs: `local/crewdeck-arm1-20261211-192647/`.
- K1 / K2 credited for CrewDeck: arm 0 control on record FAILs (K1 0.9267, K2 p95 5.18 m under v3). CrewDeck defaults
  to 1 (code, shipped ini, release overrides) by the owner's rule (2026-12-08: a feature with a PASS defaults on).
- Not shown: the two-machine case (relay latency), corpse placement C1 (unjudged).

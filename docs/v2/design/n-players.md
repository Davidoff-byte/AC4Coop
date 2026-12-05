# N players (3-4): audit and fixes (2026-12-01)

Branch `feat/n-players` (from `rewrite/v2` f3279ae). v2 was written for N players (`net::kMaxPeers` 8, per-peer tables,
NetId owner byte) and built and run for two. This note lists every two-player assumption found, what each one did with a
third player, and what was done about it. Line numbers are those of f3279ae.

Two-player behaviour is unchanged by construction: with `[Coop] Players=2` (the default and the shipped ini) the host never
relays, the wire bytes are the old ones (unit test `session_relay_off_for_two_slots`, codec golden vectors), and every
module change below picks the same peer, value or label as before when there is one partner. Evidence of the checks:
`docs/v2/evidence/npeers-2026-12-01.md`.

## 1. Method

- grep over `v2/` (not `tests/`): `SelfId`, `kMaxPeers`, `PeerLive`, `LivePeers`, `IsHost`, `? 1 : 0`, `== 0 ? 1 : 0`,
  `PuppetEntity(`, `GhostEntity(`, `peer != `, `e.peer`, `p < 4`, `[4]`, `[8]`, `Players`, `PostEvent(` (261 hits);
- every hit read in its function, and every sync module read end to end for host/guest splits: `avatar`, `combat`,
  `forts`, `ghostfaction`, `guards`, `marker`, `owned`, `owners`, `peership`, `presence`, `regroup`, `shipfire`, `ships`,
  `weather`, `worldtime`; the net layer `net.cpp`, `session.cpp`, `codec`, `reliable`; the engine slot tables `pvp`,
  `shipfire`, `faction`, `puppet`;
- the rig scripts `tools/scenarios/S-boot.ps1`, `S-link.ps1`, `tools/arrange_windows.ps1`, `tools/two_copy.ps1`.
Not covered: `dev/` probes (DevTools only), `engine/scimitar/` (v1 engine wrappers, no peer logic), the lobby UPnP/STUN
code (host only, peer-count free).

## 2. The blocker: the link is a star, and nothing crossed it

`net/session.cpp`: a joiner has exactly one peer, the host (`OnWelcome` 89: `Reset(peers_[0], ...)`). `SendState` (206)
and `PostEvent` loop over that table, so on a guest:
- its STATE (body, guards it owns, its Jackdaw, presence) reached the host only;
- `PostEvent(kAllPeers)` reached the host only, and `PostEvent(<another guest>)` found no peer and returned true with
  nothing sent (the ownership core's directed Claim / Damage / Grant to a guest owner were lost silently);
- `PeerLive(<another guest>)` was always false, so no module ever saw the other guests.
With three players each guest saw the host and nothing of the other guest: no body, no ship, no owned guards.

**Fix: the host relays** (session.h/.cpp, codec.h/.cpp). A full mesh would need guest-to-guest hole punching that the
lobby (UPnP/STUN on the host only) does not have; every guest already has a working link to the host.
- **STATE**: the host hands a guest's STATE body to its own modules as before and forwards the records to every other
  guest in a new datagram `STATEFWD` (type 7): origin u8 | fseq u32 | the body's stamp | count | records. The stamp is
  already host time. A body that no longer fits with the 5 extra bytes is split; the pieces share one fseq, and a guest
  drops a forward older than the newest it took from that origin (newest wins, as for STATE).
- **EVENTS**: a guest's event for another guest (or for `kAllPeers`) goes to the host *routed*: len's top bit set,
  then origin u8 | dest u8 (`codec.h` Event). The host delivers the `kAllPeers` ones to itself and pushes the event,
  routed and with the origin it saw on the link (a guest cannot speak for another), into each target guest's reliable
  stream. Each hop is reliable and ordered, so every event arrives once and in order per origin. While a target's window
  is full the host does not accept the event (it stays unacked and the guest sends it again): the relay never drops a
  reliable event (`session_relay_backpressure_never_drops`). Plain events are written exactly as before.
- **ROSTER** (type 8): every 250 ms and on every join, leave or link edge the host sends each guest the guests it holds
  (id, live at the host, the slot's join counter). A guest turns it into the same `OnPeer` / `OnLink` edges it gets for
  the host, so `net::PeerLive(id)` and every module's per-peer join / leave handling work for the other guests unchanged.
  A new join counter for a slot is a new guest (leave + join), so a restart between two rosters is not missed. When the
  link to the host goes down, the other guests go down with it; when the host leaves, they leave.
- **Gate**: `Relay()` is the host's `[Coop] Players > 2` (a joiner learns it from WELCOME). `Players` is capped at 4
  (`net::kMaxPlayers`, net.cpp) because the ship modules keep partners' ghosts in slots 0..3 (s3).
- **Cost**: each guest's stream crosses the host twice (in, and out once per other guest). Measured in S-three run 1
  (three copies, 10 min, idle in Havana): the host forwarded 82,400 STATEFWD datagrams (443,073 records) and 1,144
  events, ~137 forwards a second; it sent each guest ~104-106k datagrams against ~54k received from each.
- Stats: `[Stats] net relay host=<0|1> live=<mask> fwdState fwdRecords fwdEvents held routedIn badRoute rosterTx rosterRx
  staleFwd unknownFwd` every 5 s while the relay is on.

## 3. Sync modules

| # | where (f3279ae) | assumption | with 3+ players | done |
|---|---|---|---|---|
| 1 | `net/net.cpp:324` | `Players` clamped to `kMaxPeers` (8) | 5-8 slots would exceed the 4 ghost slots (#9) | capped at `kMaxPlayers` 4, logged |
| 2 | `sync/owned.cpp:547` (Guards=2, default) | a higher peer's loose-body grace uses "the first lower peer with a position" | guest 2 next to guest 1's player (not the host's) took the short grace and announced bodies guest 1 was about to announce (S-handover run 7's orphaned replica builds) | every lower peer within 60 m counts; two players: the same peer 0 |
| 3 | `sync/owned.cpp:934` | fight diagnostic: "the other player's body" = `PuppetEntity(self == 0 ? 1 : 0)` | a guard fighting guest 2's body on guest 1 printed "other" | any partner's body; two players: the same label |
| 4 | `sync/regroup.cpp:51, 92` (RegroupKey) | the target is the first live partner (lowest id) | the key always went to the same partner | each press goes to the next live partner after the last one chosen; two players: the one partner |
| 5 | `sync/shipfire.cpp:79` | stats `ghost=` of peer `self == 0 ? 1 : 0` | a guest (self != 0) reported only peer 0's ghost, the host only peer 1's | count of partners' ghosts (two players: the same 0/1) |
| 6 | `sync/peership.cpp:697, 701, 704` | keep-far / remove probe logs: `g_g[0]` else `g_g[1]` distance | another partner's ghost distance unlogged | the lowest partner's ghost (two players: the same value) |
| 7 | `sync/combat.cpp:57, 161, 182, 214-281, 289, 311, 384` (`[Coop] Combat`, default 0) | the phase-3c stand-in: the guest is peer 1 (`PuppetEntity(1)`, `e.peer != 1`) | guests 2-3's sight redirect, fight intents and shots are ignored | **not generalised**: the 3c stand-in is off by default and slated for removal (coop-model.md s5); a warning at init with `Players > 2`. The oracle count `fight::Watch(0, PuppetEntity(1))` (289) counts peer 1's body only |
| 8 | `sync/ships.cpp:72-73, 738` (`[Coop] Boarding`, default 0) | one boarder per host ship (`boardPeer`), and the host tells no other guest that a guest boards | two guests boarding one ship: the later one overwrites `boardPeer`; a third copy's bound hull follows the host's stream only (the sink reaches it through the stream, ships.cpp:388) | **documented, not fixed**: no arbitration of two boarders (UNVERIFIED in game) |
| 9 | `engine/pvp.cpp:16, 88, 110`, `engine/shipfire.cpp:15, 39`, `engine/faction.cpp:73`, `sync/ghostfaction.cpp:39, 62, 86, 99`, `sync/shipfire.cpp:37, 76` | partners' ghost ships in slots 0..3 indexed by peer id | peer ids 4-7 have no slot | ids stay 0..3 under the cap of 4 (#1) |
| 10 | `engine/puppet.cpp:38` | the pad guard gives each partner's body the first free pad of 8 | 2-3 partners' bodies take pads 1-3 (the player has pad 0) | none needed; two bodies at once is what the three-copy run checks |
| 11 | `net/net.cpp:104` | same-PC instance slots 1..4 (manual mode: slot 1 hosts, 2-4 join) | four copies at most on one PC | none needed for 3-4 |

Modules read and found N-generic (per-peer tables or host-to-everyone): `avatar` (one remote per peer id, puppet per
peer), `owners` (directed posts to the owner, broadcasts to every up peer, lower-id tie-breaks; 4-peer test added),
`guards` (Guards=1: announces per peer, centers from every live peer), `marker` (one icon per peer, key = that
entity's cell), `presence` (beats per peer), `forts` and `shipfire` (kAllPeers, replayed by the sender's ghost),
`peership` (one ghost per peer id; PvP hits go to the hit ghost's owner), `ships` (host streams to all; `NearAnyPlayer`
over every live peer; AI hits to the hit ghost's owner), `weather` / `worldtime` (host to all).

## 4. Limits that stay (with 3-4 players)

- **The host is the hub.** The host leaving ends the session for everyone (no host migration); a guest whose host link
  drops loses the other guests until it is back. Guest-to-guest latency is two hops.
- **Owners are per thing, not per pair.** R-own-3b (near) and R-own-3 (distance) compare the claimant with the owner
  only: with three players near one guard the first claim that the owner accepts wins and the 5 s tenure holds it
  (owners.cpp `OnClaim`); covered by `owners_random_walk_four_star` (no double owner, 32 things, 4 machines).
- **Ships**: one engine-built Jackdaw ghost per partner (PeerShip): 2-3 ghosts at once on one copy are untested in game
  (UNVERIFIED); boarding #8.
- **Combat 3c** #7.
- **Same-PC rig**: at most 4 copies (#11). Three copies: at most 792 MB private each, 2362 MB together, median tick
  49.4-50 Hz (S-three run 1).
- **Not run with three players yet**: guards and fights (ownership hand-over between two guests), ships, a guest or the
  host leaving mid-session (unit tests only).

## 5. Verification

- Unit tests (`v2/tests`): codec `codec_routed_event_roundtrip`, `codec_statefwd_and_roster_roundtrip`; session
  `session_relay_three_join_roster`, `session_relay_state_and_events_lossy` (4 machines, 60 s, 5 % loss per hop:
  every event stream exact, records monotonic), `session_relay_backpressure_never_drops`, `session_relay_split_state`,
  `session_relay_leave_rejoin`, `session_relay_host_gap_marks_guests_down`, `session_relay_off_for_two_slots`; owners
  `owners_random_walk_four_star`. Negative control: with `Relay()` forced false, 6 of the 7 session relay tests fail
  (the seventh is the two-slot test, which must pass either way).
- Gates: `tools/spine_gate.py`, `tools/v2_ini_check.py`.
- In game: S-three (`tools/scenarios/S-three.ps1`, oracle pre-registered in its header and in the evidence file): run 1
  PASS (link held with 0 drops, each of the three copies drew both partners' bodies, no crash).

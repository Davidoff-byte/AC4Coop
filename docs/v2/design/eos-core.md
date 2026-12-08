# EOS core: server browser and connection without VPNs, port forwarding or IP codes

Status: **design, 2026-12-08, before building.** Owner (2026-12-08): "make a server browser ... I want this to be our
core. Free of Radmin, free of all that."

## Why
Every two-machine attempt so far needed something outside the mod: a LAN, Radmin VPN, a copied IP code, UPnP on the
router, STUN, or a forwarded port. The owner's own line is double NAT. Two-machine run 1 failed on the clock, but its retry
copied the wrong code and the Radmin guest hung while joining (`docs/v2/evidence/two-machine.md`).

## What other projects do (prior art)
| project | finding | connection |
|---|---|---|
| Elden Ring Seamless Co-op | Steam lobby keyed by a password | Steam P2P plus Valve's relay |
| sm64coopdx | a public lobby list plus private lobbies with a password (CoopNet) | its own server for discovery; P2P with a relay fallback |
| Skyrim Together, FiveM | a master server list | direct connection, with servers that forward their ports |

Common pattern: **a lobby service lists sessions and a relay guarantees the connection.** Nobody types an IP.
We run no servers (team rule: no infrastructure unless a sync step needs it). Players own AC4 on Steam *and* on Ubisoft, so
a store's lobby service would exclude one group. So: **Epic Online Services (EOS)**:
- free and store-neutral;
- lobby search is the browser;
- P2P has NAT punch-through first and Epic's relay as the fallback.

Already proven here (`docs/design/eos-transport.md`):
- device-ID login, a public lobby, and search by attribute against Epic's live backend;
- P2P between two PCs in different hemispheres, 1201/1201 packets echoed (2026-11-15).

## Architecture
```
 game (x86 ASI, v2/net)  --UDP 127.0.0.1-->  eos_bridge.exe (x64, EOS SDK)  --EOS P2P / relay-->  partner's bridge
```
- **Why a bridge process:** the EOS SDK ships no Win32 DLL, so EOS runs in a 64-bit `eos_bridge.exe`. The ASI starts it,
  in a job object that kills it with the game, and passes `--parent <pid>` so the bridge also quits when the game is gone.
  The game keeps its protocol-v2 UDP session unchanged; only the address it talks to is the local bridge.
- **N players:**
  - The host's bridge opens **one loopback socket per remote player** (127.0.0.1:ephemeral), so the host's session sees
    each guest at its own address, exactly as over UDP.
  - A guest's bridge has one socket; its remote is the lobby owner.
  - Lobby MaxMembers = `[Coop] Players`.
- **Packet size:** EOS P2P caps a packet at 1170 B (`EOS_P2P_MAX_PACKET_SIZE`). `kMaxDatagram` goes from 1200 to 1170
  (`v2/net/codec.h`) for every transport. A larger datagram is dropped and counted by the bridge (`tooBig`), never split.
- **Firewall:** the game socket binds 127.0.0.1 in EOS mode, so there is no Windows Firewall prompt for the game. EOS
  makes its own outbound connections.
- **Lobby:**
  - Bucket `ac4coop:v2`, permission PUBLICADVERTISED, join by id enabled, presence off, host migration off.
  - Public attributes: `VER` (protocol + build: only matching builds list each other), `NAME` (`[Net] ServerName`),
    `CODE` (6 characters for sharing), `BROWSE` (1 = listed, 0 = code only: a private lobby).
  - Players and free slots come from the lobby's own details.
- **Login:**
  - Connect device ID: no Epic account and no sign-in window.
  - On `AuthExpiration` the bridge logs in again (sessions longer than the token, about 1 h).
  - Test only: `--fresh-identity` deletes the device ID first. Two bridges under one Windows user are otherwise the same
    EOS user (measured 2026-12-08: PUID 000252c6... in both, also with APPDATA / LOCALAPPDATA / USERPROFILE redirected).
- **Bridge modes:**
  - `host --name --players --ver [--private]`
  - `join --lobby <id> | --code <C>`
  - `list --ver --out <file>`: one shot, one TSV line per lobby: id, name, members/max, code.
  - Each mode writes a one-line status file (state, code, link DIRECT / RELAYED, peers, lobby).

## Where the user meets it
- **Launcher (ImGui, x86):** *Host* (name, public or private, players), *Browse* (Refresh runs `eos_bridge list`;
  shows name, players, version; *Join*), *Join by code*. It writes `[Net] Transport=eos`, `Mode`, `EosLobby` /
  `JoinCode`, `ServerName`, `Public`, then starts the game. The game joins at once, so SaveFollow's window holds.
- **In game:**
  - The window title shows the bridge state and the host's code; F7 copies the code.
  - F8 joins the code on the clipboard (the bridge restarts as `join --code`).

## Config (`[Net]`)
| key | meaning |
|---|---|
| `Transport=udp\|eos` | code default `udp` until E2 passes; then default `eos` (the owner's call is made: "our core") |
| `ServerName` | the name shown in the list; default "AC4 co-op" (never the Windows user name) |
| `Public` | 1 = listed in the browser, 0 = code only |
| `EosLobby` | join: the lobby id from the browser |
| `JoinCode` | join: in EOS mode, the 6-character code |
| `EosRelay=allow\|force` | test |
| `[Dev] EosFreshIdentity` | DevTools only, test |

UPnP, STUN and the LAN/VPN codes stay for `Transport=udp` only.

## Oracles (pre-registered, before any run)
- **E1 (bridge, no game)**, on one PC with `--fresh-identity` on the second bridge. Run with relays allowed, then with
  relays forced:
  - `list` returns the host's lobby with its NAME and VER;
  - join by lobby id and join by code each connect;
  - `udp_probe.py` 1200 packets of 1170 B each way, loss < 1 %, in order not required;
  - a 1171 B packet is counted `tooBig`;
  - a third bridge's join is refused when players = 2.

  PASS iff all hold in both relay modes.
- **E2 (game)**: S-link with both copies `Transport=eos` (the host `Mode=host`, the guest `Mode=join EosLobby=<listed
  id>`), 10 min, Havana save. PASS iff:
  - S-link L1-L6 PASS (L6 reload exception);
  - both bridges `connected`;
  - 0 crash contexts;
  - no `[Eos]` error lines.

  Once with relays allowed, once forced.
- **E3 (launcher, offline)**: `--list-file` fixture rows are shown. Join writes the five `[Net]` keys. Host writes
  `Mode=host`, `ServerName`, `Public`. `--report` checks both.
- **E4 (two machines, the owner)**: the owner hosts from the launcher, a friend joins from the browser. PASS = the
  two-machine runbook's checks.

## Runs
| run | relay | verdict | numbers |
|---|---|---|---|
| E1 run 1 | allow | **INVALID** (harness) | `Start-Process` split the `D:\Default Project` paths at the space; every bridge failed-platform |
| E1 run 2 | allow | **FAIL** (L only) | hosting; A by lobby id and B by code connected DIRECT (NAT Strict on this PC); probes 1200/1200 back each (rtt median 37.7 / 34.0 ms, p95 46.7 / 46.2); C refused full; 1171 B counted tooBig. L: the list ran the moment the host reported hosting and found 0; a second probe found the lobby 20 s after it was made, also as the host's own user |

Amendment 1 (after run 2, before run 3; checks unchanged): L retries `list` every 3 s for up to 30 s (a Refresh), because a
new lobby reaches EOS search with a delay.
| E1 run 3 | allow | **PASS** | every check; L found the lobby (amendment 1); A, B DIRECT; probes 0 % loss |
| E1 run 3 | force | **FAIL** (A, B probes) | every link RELAYED, rtt median 259 ms (p95 342 / 670); loss 2.0 % and 6.5 % (bar 1 %): 71 of 2400 lost guest -> host, 31 of 2329 host -> guest, sendFail 0 (lost inside the relay path, not in our queues). The probe is 1170 B at 60 Hz (~70 KB/s each way); the game's host sends ~20 KB/s at 84 datagrams/s, max 1045 B (S-release run 9 `[Stats] netbytes`), and its STATE stream is unreliable by design (events resend). E1 stays FAIL in force mode; E2 with relays forced is the game-level check |

Amendment 2 (before E2 run 1; checks unchanged): on one PC, S-link runs both copies in `Mode=manual` with
`-Set Net.Transport=eos` (plus `Net.EosRelay=force` for the forced run). The host copy's bridge hosts; the joining copy
reads the host's code from `eos\manual_code.txt` (written by the host copy once its lobby exists) and joins by code with a
fresh EOS identity. Join by lobby id is covered by E1. The game folder gets an `eos\` folder (bridge, EOS SDK DLL, eos.ini)
for the run. Builds: DevTools from this commit.

| run | relay | verdict | numbers |
|---|---|---|---|
| E2 run 1 | allow | **FAIL** (L4 only) | ASI b7241e3e (c8cedd0 DevTools), bridge dbd7bf86. S-boot PASS both; both bridges `connected` DIRECT (guest 14.6 s, host 20.6 s after boot), 10 min, link downs 0/0, beatGaps 0/0, bridge sendFail 0 / tooBig 0, 0 crash contexts, no `[Eos]` error lines. L1 L2 L3 L5 L6 PASS. **L4: joiner \|offset\| p95 14649 us** (bar 2000), max 15245; offsets swing -13.7 .. +7.1 ms, rtt 33-48 ms on one PC |

Cause of the L4 FAIL (static, `v2/eosbridge/main.cpp` pump loop): the loop ends in `Sleep(1)` without `timeBeginPeriod`, so
at Windows' default timer (~15.6 ms) each bridge holds a packet 0-15.6 ms, twice per direction (sender bridge's UDP poll,
receiver bridge's P2P poll). The NTP-style offset is off by half the direction asymmetry: random per sample, up to ~15 ms.
E1's rtt ~35 ms on one PC has the same cause. Fix: `timeBeginPeriod(1)` around the pump loop (bridge 93a37edd). The ASI and
the oracle are unchanged; E2 run 1 stays FAIL.

E3 (launcher, offline) run 1, launcher at the commit that adds this line: **PASS**. Fixture of 2 rows: both shown
(`--report` `lobbies=2`). Browse-join row 0 wrote `Transport=eos Mode=join EosLobby=lobbyAAA JoinCode=` (+ `RequireArm=1`);
`--join-code hjklm4` wrote `JoinCode=HJKLM4` and cleared `EosLobby`; `--host-name "Test Ship"` wrote `Mode=host
ServerName=Test Ship Public=1 Players=2`; the eos\ folder (bridge, SDK DLL, eos.ini) was installed into the game folder.
| E1 run 4 | allow | **PASS** | bridge 93a37edd (1 ms timer): every check; links DIRECT; probe rtt median 4.3 ms p95 6.6 ms (run 3: ~35 ms), loss 0 % |
| E2 run 2 | allow | **PASS** | ASI b7241e3e (unchanged), bridge 93a37edd. S-boot PASS; both bridges `connected` DIRECT (22.7 / 28.7 s), 10 min; L1-L6 PASS: downs 0/0, **clock \|offset\| p95 1113 us** (max 1290; run 1: 14649), beatGaps 0/0, presence ageUs avg 13.4 / 20.8 ms (run 1: 40.8 / 42.4); guest rtt 5.0 ms; bridge sendFail 0 / tooBig 0, udpIn = p2pOut both ways; 0 crash contexts; no `[Eos]` error lines |
| E2 run 3 | force | **FAIL** (L4 only) | ASI b7241e3e, bridge 93a37edd. Both bridges `connected` RELAYED (13.1 / 18.6 s), 10 min; downs 0/0, beatGaps 0/0, loss 270 / 283 of ~44k (0.6 %), rtt 239 ms (Epic's relay), presence ageUs avg 137 / 144 ms, bridge sendFail 0 / tooBig 0, 0 crash contexts, no `[Eos]` error lines. L1 L2 L3 L5 L6 PASS. **L4: \|offset\| p95 2013 us** (bar 2000), max 2609. Stands FAIL |

Transport default (2026-12-08, the owner: "i want this to be our core"): `[Net] Transport` defaults to `eos` in code and in
the shipped ini from the commit that adds this paragraph. Verified: E1 (allow) PASS, E2 run 2 (allow, the default relay
mode) PASS, E3 PASS. Not verified: the relayed path (E1 force FAIL on loss at 3.5x the game's load; E2 run 3 FAIL on the
clock by 13 us, every link check held), and anything on two machines (E4). A copy without the eos folder falls back to
udp (logged). Pre-registered F1 (fallback, before its run): S-link 10 min, the flip build (DevTools), the shipped ini
(Transport not overridden), the game folder's `eos\` renamed away. PASS iff S-link L1-L6 PASS, both copies log
`Transport=eos falls back to udp`, and neither logs `[Eos] bridge started`.

| run | verdict | numbers |
|---|---|---|
| F1 run 1 | **PASS** | ASI e85497e4 (8bab50e DevTools, tree clean), shipped ini, game folder without eos\: S-link L1-L6 PASS (downs 0/0, beatGaps 0/0, presence ageUs avg 15.5 / 19.2 ms); each copy logged the `[Eos] ... falls back to udp` warning once and no `bridge started`; 0 crash contexts |

## The clock bias through the bridge (after E2 run 3, before any change)
The joiner's offset is not noise around 0 but a constant bias plus noise (the `[Stats] net` offset lines, sync=1):

| run | path | n | mean | sd | p95 \|offset\| |
|---|---|---|---|---|---|
| F1 run 1 | udp (no bridge) | 120 | +4 us | 7 us | 14 us |
| E2 run 2 | EOS DIRECT | 116 | -504 us | 432 us | 1044 us |
| E2 run 3 | EOS RELAYED | 118 | -897 us | 695 us | 1968 us |

So PeerClock is exact on udp, and the bias comes from the bridge. Offset = (guest->host delay - host->guest delay) / 2, so
host->guest is ~1-1.8 ms slower. Cause (static, `v2/eosbridge/main.cpp` loop at bridge 93a37edd): `Tick; Pump; Sleep(1)`.
A datagram from the game waits in the loopback socket for the next Pump (0-1 ms), then EOS_Send only queues it until the
next Tick, after the Sleep (~1 ms). The guest's PING leaves its game at a random phase of the guest bridge's loop (wait
~0.5 + 1 ms); the host's PONG leaves the host game ~0.1 ms after the host bridge's Pump handed it the PING, so it nearly
always waits a full loop (~1 + 1 ms). The PONG leg is slower by ~0.5-1 ms per sample, and the min-rtt pick prefers the
samples where the PING was fast, which skews it further. UNVERIFIED until the probe below.

Fix (bridge only; the ASI, PeerClock and every oracle unchanged): the loop waits on its loopback sockets (`select`, 1 ms
timeout) instead of `Sleep(1)`, forwards game datagrams to EOS the moment they arrive, and Ticks right after, so both
directions leave at once and only the receiving bridge's poll (0-1 ms, the same for each direction) remains.

Pre-registered, before the change is built:
- **K1 (clock probe, bridge only, no game)**: `tools/eos_bridge/e_clock.ps1`: a host bridge whose game is
  `clock_probe.py echo` (replies at once, like the game's PONG) and a fresh-identity guest bridge whose game is
  `clock_probe.py ping` (10 Hz, 600 pings). Both probes read the same QPC, so one-way delays are measured, not inferred.
  Reported: one-way medians each way, rtt median, and the NTP offset's mean and p95 |offset| (raw samples and the 2 s
  min-rtt pick, as PeerClock). Runs: bridge 93a37edd, then the new bridge; relays allowed, then forced.
  - H1 (cause) holds iff with 93a37edd the host->guest median minus the guest->host median is >= +400 us in both modes.
  - The fix PASSES K1 iff with the new bridge, in both modes: |mean min-rtt offset| <= 300 us, and the rtt median is not
    higher than with 93a37edd.
- **E2 run 4 (force)** and **E2 run 5 (allow)**: E2 exactly as pre-registered above (S-link L1-L6 with L4 at 2000 us,
  both bridges connected, 0 crash contexts, no `[Eos]` error lines), ASI b7241e3e unchanged, the new bridge. E2 run 3
  stays FAIL whatever run 4 shows.

| run | bridge | relay | verdict | numbers (us) |
|---|---|---|---|---|
| K1 run 1 | 93a37edd | allow | H1 holds | DIRECT, 600/600; guest->host med 1725, host->guest 2291, **asym +566**; rtt med 4100 p95 6300; raw offset mean -256 p95 1284; pick mean -541 p95 984 (the game's E2 run 2: -504) |
| K1 run 2 | 93a37edd | force | **H1 fails** | RELAYED, 591/600; guest->host 122544, host->guest 122147, **asym -397**; rtt med 244822 p95 253006; raw mean -10 sd 3406 p95 3942; pick mean +579 p95 1866 |

So H1 holds on the direct path only. Relayed, the relay's own jitter (one-way p5..p95 ~120..127 ms each way) swamps the
loop's 0.5 ms, and the bias of the min-rtt pick changes sign between runs (+579 here, -897 in E2 run 3): a 2-4 s min-rtt
pick from ~30 samples is a noisy estimator when the jitter is symmetric and wide. Offline, on K1 run 2's samples (one
estimate per sample, the first 10 % skipped): the min-rtt pick p95 |error| 1552; a median over 10 s 253 but it lags a
drifting clock (+100 ppm synthetic: 527, 20 s: 998); a least-squares line over 10 s 1280 (the slope is noisy); **the median
over 10 s of the offsets detrended by a least-squares slope over 60 s: 425, and 420 / 369 at +100 / -100 ppm**.

Amendment 3 (after K1 runs 1-2, before any new build runs; every bar unchanged):
- PeerClock's estimate becomes the detrended median: the slope from a least-squares fit of every sample of the last 60 s
  (0 with fewer than 20 samples or under 10 s of span; clamped to +-200 ppm), the level the median of the last 10 s of
  offsets moved to now along that slope. A step (> 50 ms) clears the history. The step / slew rules and the rtt it reports
  (the 2-4 s min, for the reliable channel's RTO) are unchanged. New unit test: relay-like jitter (120 ms each way).
- K1 also prints `dmed` (that estimator, computed by `clock_probe.py`); reported, not judged.
- E2 runs 4 and 5 use a new DevTools ASI with that PeerClock, plus the new bridge. Their oracle is E2's, unchanged.

Unit tests (`v2/tests`, the commit that adds this line): 2801/2801. New `peerclock_relay_jitter` p95 639 us and
`peerclock_relay_drift` (100 ppm) 534 us, bar 1000. The simulated pongs are now fed in arrival order (with 120 ms + bursts
they overtake each other; the session never sees them out of order). Negative control: the old min-rtt PeerClock fails both
(1150 / 1139 us), and is worse on every existing case (internet 863 vs 540, drift 229 vs 110, lan 56 vs 29).

| run | bridge | relay | verdict | numbers (us) |
|---|---|---|---|---|
| K1 run 3 | 3cf29e9c | allow | **fix PASS** | DIRECT, 600/600; guest->host 1197, host->guest 1094, **asym -103** (run 1: +566); **rtt med 2403** (4100) p95 3421; pick mean **-92** (-541) p95 392; dmed mean 23 **p95 60** |
| K1 run 4 | 3cf29e9c | force | **fix FAIL** | RELAYED, 593/600; guest->host 118982, host->guest 122530, asym +3548; rtt med 241745 (run 2: 244822); raw mean -1597; pick mean **-1423** p95 3142; dmed mean -1737 p95 2086 |

K1 run 4 is the relay route, not the bridge: the one-way floors differ, guest->host min 116188 / p5 116803 and
host->guest min 118650 / p5 119619 (+2462 / +2816), while in K1 run 2 they were -728 / -229. Two-way timing cannot see a
fixed path asymmetry (NTP's known limit); every estimator reads half of it as clock error. So on a relayed link the clock
error is half the asymmetry of the route Epic assigns that session (here 0.1 and 1.4 ms), and E2 with relays forced can
pass or fail L4 by the route alone. The direct path is fixed.

| run | relay | verdict | numbers |
|---|---|---|---|
| E2 run 5 | allow | **PASS** | ASI db2cb2eb, bridge 3cf29e9c. S-boot PASS; both `connected` DIRECT (19.8 / 14.3 s), 10 min; L1-L6 PASS: downs 0/0, **clock \|offset\| p95 63 us** (max 105; mean +38 sd 17; run 2: 1113), guest rtt 1.8 ms (run 2: 5.0), lost 0, beatGaps 0/0, presence ageUs avg 11.4 / 21.2 ms; bridge sendFail 0 / tooBig 0, udpIn = p2pOut both ways; 0 crash contexts; no `[Eos]` error lines |
| E2 run 4 | force | **FAIL** (L3, L4) | ASI db2cb2eb (235d962 DevTools, clean), bridge 3cf29e9c. S-boot PASS; both `connected` RELAYED (19.9 / 13.4 s), 10 min. **L3: 3 recovered drops each side**, at the same moments on both copies (silent 501-503 ms, up after 0.6-1.2 s), no bridge error, sendFail 0, no connection-closed line. **L4: p95 2059 us**, offsets mean +1660 sd 231 (run 3: -897 sd 695): the noise fell 3x, the bias is the route's. L1 L2 L5 L6 PASS, beatGaps 0/0, 0 crash contexts |

Both copies going silent at once fits a relay outage, but a stall of either bridge would silence both directions too, and
E2 run 3 (bridge 93a37edd, the old loop) had 0 drops. Pre-registered before run 6: the bridge prints, per 5 s stats line,
`loopMaxMs` (the longest pump-loop period) and `rxGapMaxMs` (the longest gap between P2P data packets received).
**E2 run 6 (force)**: E2's oracle unchanged, ASI db2cb2eb, the instrumented bridge. Attribution of any link drop: a
bridge stall iff that bridge's `loopMaxMs` >= 400 in the stats line covering the drop; the path iff both bridges'
`loopMaxMs` < 50 there and `rxGapMaxMs` >= 400 on both.

| run | relay | verdict | numbers |
|---|---|---|---|
| E2 run 6 | force | **PASS** | ASI db2cb2eb, bridge f941b8fe (instrumented). Both `connected` RELAYED, 10 min; L1-L6 PASS: **downs 0/0**, **clock \|offset\| p95 1650 us** (max 1865), beatGaps 0/0, presence ageUs avg 137 / 137 ms; 0 crash contexts. Bridges while connected: loopMaxMs max 11.1 / 11.1, rxGapMaxMs max 208 / 208. (Each bridge's first stats line holds one 1.3 s period: the blocking lobby create / join, before the game link.) No drop, so nothing to attribute: E2 run 4's drops stay unattributed |

Relayed path so far: E2 runs 3 and 4 FAIL, run 6 PASS. The loop never stalled in run 6. The clock error on a relayed
link is half the route's asymmetry and varies by session (E2 runs 3 / 4 / 6: offset means -897 / +1660 / -1395 us; sd 695 / 231 / 178), so L4 at
2000 us holds or not by the route; the drops of run 4 have one sample. Direct (the default): E2 run 5 PASS at 63 us.

## E4 runbook (two machines, the owner and a friend on different networks)
1. Both: unzip the same `AC4Coop-Launcher-<commit>.zip` (`tools/package_launcher.ps1`) anywhere and run
   `AC4CoopLauncher.exe`; it must show "Supported game build".
2. Host: the Host tab, a server name, Listed, 2 players, HOST AND PLAY. The 6-character code is in the game's title.
3. Friend: the Browse tab, Refresh (a new game shows up about 20 s after the host's game reaches the title), select it,
   JOIN. Or the Join by code tab with the host's code.
4. Play at least 20 minutes together: meet, on foot with guards, at sea with AI ships.
5. Both: the launcher's Advanced section, Save logs; the zip on the Desktop goes to the owner.
6. Judge: `py -3.14 tools/two_machine_judge.py <host zip> <guest zip>`. PASS = every S-2pc gating check
   (`docs/v2/evidence/two-machine.md`); C3 reports `EOS DIRECT` or `EOS RELAYED` (EOS does not expose the partner's
   address, so "different networks" is the testers' statement, recorded with the run).

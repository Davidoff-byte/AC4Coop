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

## Relay loss (K2, pre-registered 2026-12-08, before any run)
The owner: fix EOS's weak spots. On record: E1 force lost 2.0 / 6.5 % at 1170 B x 60 Hz (~70 KB/s); E2 run 3 (game,
force) lost 0.6 % at ~20 KB/s and 84 datagrams/s; E2 run 4 had 3 drops of ~0.5-1.2 s. The fix depends on the cause, so
measure first.

**Bridge instrumentation** (bridge fb81e675): `interrupts` (EOS_P2P_AddNotifyPeerConnectionInterrupted, cumulative, and a
line with the time), `queueFull` (EOS_P2P_AddNotifyIncomingPacketQueueFull, cumulative), `inQMax` / `outQMax` (the peak
packet count of EOS's incoming / outgoing queue per 5 s, read after each Tick, before we drain).

**K2 run** (`tools/eos_bridge/e_loss.ps1 -Relay force`): host bridge `--echo`, fresh-identity guest by code,
`udp_probe.py --sweep`: five mixes, ~30 s each, two interleaved rounds (so drift over time is not read as a load
effect): A 240 B @84 Hz (the game's average), B 1045 B @20 Hz, C 1170 B @60 Hz (E1), D 240 B @250 Hz, E 600 B @84 Hz.
Loss is round trip (both legs); the bridges' counters give each direction.

**Decision rule** (each read on the two-round totals):
- `queueFull` > 0 on either bridge: our receive side drops - raise the queue with EOS_P2P_SetPacketQueueSize first.
- **Load-driven** iff loss(C) >= 2 x loss(A) and loss(E) > loss(A) and the longest run in C is < 10 packets: the fix is
  fewer bytes per second (the game's state stream).
- **Packet-rate-driven** iff loss(D) >= 2 x loss(A): the fix is fewer, larger datagrams (coalescing).
- **Outage-driven** iff at least half of all lost packets fall in runs >= 10 packets (>= ~120 ms at 84 Hz) and the
  loss rates of A, C, D, E are within 2x of each other: bandwidth will not help; the fix is tolerating the gaps (link
  hysteresis on a relayed link, the event channel's resend timing).
- Else: no single cause; report the numbers, no fix from K2.

**K2 run 1** (2026-12-08 18:31, bridge fb81e675, force, one PC, NAT Strict, both links RELAYED, rtt median 241 ms):

| mix | round-trip loss r1 / r2 | both rounds | loss runs | longest run |
|---|---|---|---|---|
| A 240 B @84 Hz (20 KB/s) | 4.05 / 11.75 % | 7.90 % | 182 | 11 |
| B 1045 B @20 Hz (20 KB/s) | 7.17 / 11.33 % | 9.25 % | 84 | 5 |
| C 1170 B @60 Hz (69 KB/s) | 7.94 / 10.56 % | 9.25 % | 173 | 15 |
| D 240 B @250 Hz (59 KB/s) | 10.32 / 14.07 % | 12.19 % | 505 | 64 |
| E 600 B @84 Hz (49 KB/s) | 10.75 / 10.48 % | 10.62 % | 250 | 21 |

Bridges: guest -> host lost 1711 of 29880 (5.73 %), host -> guest 1495 of 28169 (5.31 %); interrupts 0 / 0, queueFull
0 / 0, sendFail 0 / 0, loopMaxMs <= 23.5. **Rule outcome: the else branch** - not load-driven (C 9.25 < 2 x A), not
packet-rate-driven (D 12.19 < 2 x A), not outage-driven (A: 398 lost in 182 runs, ~2.2 per run). No fix follows from K2's
rule. Observed, not pre-registered: the loss is random and short (runs of 1-3 packets, ~25 ms), about the same at
every load, the same both ways, and much higher than E2 run 3's 0.6 % (the relay's quality varies by session). Not
ours to remove: it is lost after our send (sendFail 0) and before EOS hands it to us (queueFull 0).

## Relay redundancy (K3, pre-registered 2026-12-08, before any build is run)
Random, short, load-independent loss is what redundancy fixes: on a RELAYED link each game datagram is sent twice, the
copy ~40 ms later (past a typical 25 ms loss run), and the receiving bridge drops whichever copy comes second. The game
sees one datagram, at most 40 ms late when the first was lost. Doubling the bytes is safe by K2 (loss did not rise with
load, 20 -> 69 KB/s). Bridge-only, both bridges must agree: each sends `AC4B-RED1` on the control channel once it hears
from a peer, and sends redundantly only to a peer that sent it (an older bridge never does, so it gets plain packets).
Off by default: `[Net] EosRedundant` 0 = off, 1 = relayed links only, 2 = every link (test); passed to the bridge.
Datagrams over 1166 B (no room for the 4 B sequence) go once, as today.

**K3 run** (`e_loss.ps1 -Relay force -Redundant 1`), same sweep as K2. The receiving bridges count `dup` (both copies
arrived), `rec` (only the copy arrived: recovered) and the first-copy loss `p1` = (rec + lost) / sent, so the run carries
its own no-redundancy baseline. PASS iff, on the two-round totals:
- the probe's round-trip loss for A (the game's mix) <= 1 %, and <= 1/4 of 2 x p1 (two legs);
- the bridges' `RED1` handshake is logged on both, and `rec` > 0 on both;
- sendFail 0, queueFull 0.
Then **E2 run 7** (game, force, `EosRedundant=1`): E2's oracle unchanged.

Unit tests (`test_redundancy.cpp`, 6 tests, all pass): a two-state bursty relay at 8.3 % first-copy loss: 8.47 % without,
0.686 % with, no sequence number passed twice, the receiver's counters match the truth. Negative control, long outages
(~0.5 s runs): 6.62 % without, 4.70 % with (a 40 ms copy cannot bridge them, and the test requires that it does not).

**K3 run 1** (18:43, bridge d88d6a3c, force, `--redundant 1`): **FAIL**.
- Round 1 before the jam: A 0.28 % (K2: 4.05 / 11.75), B 0.17 % (K2: 7.17 / 11.33), C 3.17 % (K2: 7.94 / 10.56).
  The handshake ran (1 line each side); host `rec` 382, guest `rec` 95.
- From ~140 s (phase D: 240 B at 250 Hz, 500 packets/s with the copies) **host -> guest stopped entirely**. The guest
  received 8223 packets in all and none after. The host's EOS outgoing queue grew to 13007 packets and stayed there
  for 4 min while the load fell back to 20 KB/s, then `sendFail` (28203). No `interrupted` notice, no closed connection,
  guest -> host unaffected (0.49 % lost).
- Totals: A 50.14 %, the rest 50-100 %: the oracle fails on A and on sendFail.

**Finding (more important than the loss):** a relayed EOS connection has a rate above which its outgoing queue stops
draining, in one direction, without any notice, and does not recover when the load drops. K2 ran 250 packets/s
(59 KB/s) and 60 x 1170 B (69 KB/s) without it; K3 jammed at 500 packets/s (118 KB/s with the copies). The game sends
~84 packets/s, so it has not hit this yet, but one burst could, and the link would never recover by itself.

## The relay jam (K4, pre-registered 2026-12-08, before any run)
Find the rate. Each step is a fresh bridge pair (so a jam does not carry over), relays forced, no redundancy, one mix
for 60 s; the host's `outQMax` per 5 s line is the signal. **Jammed** iff the host's outgoing queue is >= 1000 packets
in two consecutive stats lines. Steps: 240 B at 300, 400, 500 packets/s; 1170 B at 100, 150 packets/s (117 / 175 KB/s).
Reading: the lowest jammed step in packets/s and in KB/s. The fix is built from that, not before:
- a per-peer send budget in the bridge, below the jam with a margin, spent on first copies before second copies;
- a watchdog: an outgoing queue that does not shrink for 3 s closes and reopens the P2P connection
  (`EOS_P2P_CloseConnection`; EOS reconnects on the next send), so a jam heals in seconds;
- a small outgoing queue (`EOS_P2P_SetPacketQueueSize`): queued game state goes stale in ~100 ms anyway.

**K4 run 1** (18:53, bridge d88d6a3c, force, no redundancy, a fresh pair per step, 60 s each): **no step jammed**.

| step | packets/s | KB/s | round-trip loss | longest loss run | host outQMax |
|---|---|---|---|---|---|
| 240 B x 300 | 300 | 70 | 5.73 % | 253 ms | 0 |
| 240 B x 400 | 400 | 94 | 4.80 % | 60 ms | 1 |
| 240 B x 500 | 500 | 117 | 4.45 % | 62 ms | 3 |
| 1170 B x 100 | 100 | 114 | 3.82 % | 220 ms | 1 |
| 1170 B x 150 | 150 | 171 | 2.41 % | 60 ms | 0 |

Reading: the jam is **not** a rate threshold on a fresh connection: K3 run 1 jammed at 500 packets/s after ~140 s of
mixed load, K4 ran the same rate (and 171 KB/s) clean. What triggers it is unknown (a long-lived relayed connection, a
relay-side event, the K3 sequence); it cannot be made on demand. So the watchdog, which does not need the cause, is the
fix; the budget only caps bursts (300 packets/s per peer, below K3's 500 with a margin; the game's ~84/s doubled is 168,
so it does not bite in play). Loss again 2.4-5.7 %, random, not rising with rate (K2's finding holds).

## The relay-jam guards (K5, pre-registered 2026-12-08, before any run of the new bridge)
Built (all three only with `--redundant 1|2`, i.e. `[Net] EosRedundant` 1|2):
- **Budget** (`red::Budget`, `--budget`, default 300 packets/s per peer): first copies always go and use up the budget;
  a second copy goes only while tokens are left (100 ms burst). Counted as `overBudget` on the `[red]` line.
- **Watchdog** (`red::JamWatch`): one sample a second of (outgoing queue, packets EOS accepted, sends refused). Jammed
  iff over the last 3 s the queue never emptied, >= 30 sends were tried, and fewer than 1 in 20 queued packets left.
  Then `EOS_P2P_CloseConnection` to every peer, `[jam]` logged, 10 s quiet. Only while linked (while EOS connects,
  packets wait by design). `GetPacketQueueInfo` has no per-peer form, so with 3+ players every peer is reset.
- **Slot grace**: with the guards on, a closed connection keeps the host's slot (and the game's view of that guest: its
  loopback port) for 15 s (5 s in run 1); a packet or a re-established connection clears it. Without them, unchanged (freed at once).
- **Queue**: `EOS_P2P_SetPacketQueueSize` outgoing 64 KB (`--out-queue-kb`), incoming unlimited.
- `--test-reset-at <s>`: one watchdog reset at that time (tests only), so the heal path is proven without waiting for a
  real jam (K4 could not make one on demand).

Unit tests (`test_redundancy.cpp`, 8 tests): the budget passes ~50 of 250 copies/s at 300 packets/s, and every copy with
no budget; the watchdog fires on the 4th sample of a growing queue and of a full queue that refuses sends, and never on
a loaded healthy queue, an idle one, or a span with an empty sample.

**K5a / K5b, the heal path** (`e_loss.ps1 -Relay force -Redundant 1 -Mix 240x84 -Seconds 60`, the game's mix):
K5a `-HostArgs --test-reset-at,50`, K5b `-GuestArgs --test-reset-at,40` (lands inside the mix). PASS iff, each:
- exactly one `[jam] TEST reset` line, on the side asked;
- the connection is established again on both bridges after it (`RELAYED (reconnection|new)`), and the host logs no
  `left (`;
- the probe's longest loss run <= 5000 ms, and its total loss <= 10 % (5 s of 60 s is 8.3 %).

**K5c = the K3 rerun** (`-Redundant 1`, the sweep): K3's oracle unchanged (A <= 1 % and <= 1/4 of 2 x p1; the handshake
and `rec` > 0 on both; sendFail 0, queueFull 0). Every `[jam]` line is reported; K3 run 1's FAIL stands.
Then **E2 run 7** (game, force, `EosRedundant=1`): E2's oracle unchanged.

**K5a run 1** (bridge 41df9db1): **FAIL**. The test reset fired once, but the link was out 32.4 s (probe: longest run
32369 ms, loss 54.6 %) and the host logged `left (closed)` (the 5 s grace ran out). Sequence: host `CloseConnection`
-> host `closed (reason 1)`, guest `closed (reason 2)` -> the guest kept sending, EOS queued it (64 KB full, 2403 sends
refused) -> the host got **no connection request** for ~30 s (no `asks` line; the guest's old packets were dropped as
"unknown remote socket mapping") -> `RELAYED (new)` on both ~30 s later, with the slot already gone.
Amendment (before run 2; the oracle is unchanged): after any close with the guards on, each side re-requests the
connection at once (`EOS_P2P_AcceptConnection` is "accept or request"); the guest now also binds the connection-request
notice and accepts its host (without it EOS ignores the host's request); the slot grace is 15 s, not 5.

**K5b run 1** (bridge 41df9db1, the guest resets): **PASS**. One `[jam] TEST reset` (guest); the guest's next send reached
the host as a request (`asks -> accept`), `RELAYED (new)` on both, no `left (`; longest loss run 810 ms, loss 2.04 %.
So a reset heals when the guest asks, and did not when only the host could: the amendment's diagnosis.

**Run 2** (bridge 888efe6c, with the amendment):

| run | verdict | numbers |
|---|---|---|
| K5a run 2 (host resets) | **PASS** | one `[jam] TEST reset`; both sides `reopen` at once; the first try closed again (reason 7, ConnectionFailed, 1.3 s), the second gave `RELAYED (new)` on both; no `left (`; longest loss run **1810 ms**, loss 5.06 % |
| K5b run 2 (guest resets) | **PASS** | one reset; `RELAYED (new)` on both; no `left (`; longest run **1095 ms**, loss 3.21 %. 31 s later EOS itself closed the link once more (guest reason 9, NegotiationFailed; host reason 2); the reopen healed that too. rtt p95 2369 ms (packets held during the outages) |
| K5c run 1 (K3 rerun, sweep) | **FAIL** | A **1.53 %** (r1 0.63, r2 2.42 with one 119 ms run) > 1 % and > 1/4 of 2 x p1 (p1 2.54 / 2.43 %, limit 1.24 %). Passing: handshake 1/1, `rec` 347 / 374, sendFail 0, queueFull 0, **no jam in 10 min** (K3 run 1 jammed at 140 s; not proof of the fix: K4 could not make a jam either). B 1.92, C 3.94 (1170 B: over kMaxPayload, sent once by design), D 4.12 (250/s: the budget held back 7418 / 8351 copies), E 0.75 % |

Reading K5c: in this relay session both copies of a datagram were lost 1.56 % of the time against a first-copy loss of
2.9 %; independent losses would give ~0.1 %. The losses came in bursts longer than the 40 ms spacing, unlike K2 and K3
run 1 (A 0.28 %). Redundancy halves the loss here but does not meet K3's target; `EosRedundant` stays 0 as
pre-registered. The heal path (K5a/b) is what holds.

**Amendment (before K5d):** the guards get their own switch, `--jam-guard` / `[Net] EosJamGuard` (0 default; any
`--redundant` still turns them on), so the heal path ships without the copies. **K5d** (bridge be07e38b): K5a's run and
oracle with `-Redundant 0 -HostArgs --jam-guard,--test-reset-at,50 -GuestArgs --jam-guard`. **E2 run 7** is then E2
(oracle unchanged) with `EosRelay=force` and `EosJamGuard=1` (not `EosRedundant=1`, which failed K5c), plus: the host's
`[Eos]` line says `jam guard 1` and both bridges log `outgoing packet queue 64 KB: EOS_Success`.

**K5d run 1** (bridge be07e38b, guards only): **PASS**. One `[jam] TEST reset`; `RELAYED (new)` on both; no `left (`;
longest loss run **1095 ms**, loss 7.46 % (guest->host 4.42 %, host->guest 2.04 % by the bridges; no copies). As in K5b,
EOS closed the fresh link again once (host reason 9, then 7; guest reason 2) and the reopen healed it each time: a reset
costs ~1-2 s, sometimes twice.

**E2 run 7** (ASI c6f147d7 = bf4beda DevTools, bridge be07e38b, force, `EosJamGuard=1`): **FAIL** (L3, L4).
- S-boot PASS (both copies, 27.1 Hz, 0 crash contexts); L1, L2, L5, L6 PASS; `[Eos]` lines say `jam guard 1`; both bridges
  `outgoing packet queue 64 KB: EOS_Success`, RELAYED; no `[Eos]` error lines.
- **L3: downs 4 / 3** (recovered), **L4: clock p95 2019 us** (limit 2000; max 3057).
- Attribution (E2 run 6's rule): every drop matches a bridge stats line with `rxGapMaxMs` 500-911 ms and `loopMaxMs`
  <= 3.3 ms, so the relay path went silent 0.5-0.9 s, not a bridge stall. All 7 in the first ~100 s, none after. The
  guard did nothing: `jamResets` 0, no close, sendFail 0, outQMax <= 9; the guest got one EOS `interrupted` notice.
- So relayed E2 stands at run 4 FAIL (3/3 drops), run 6 PASS, run 7 FAIL (4/3): sub-second relay silences in some
  sessions, which neither redundancy (40 ms) nor the guard (a 3 s jam) addresses. `EosJamGuard` stays 0 as
  pre-registered; what run 7 adds is 10 min in the game with the guard on and 0 false resets.

**Amendment (before E4, 2026-12-08, the owner: "whatever is best for a two machine test").** E4 runs with the relay-jam
guard on, through the package, not the code default: `tools/package.ps1 -Overrides tools/two_machine/e4.overrides
-Tag e4` sets `[Net] EosJamGuard=1` in the packaged ini and writes `files\overrides.ini`, which the launcher writes into
an existing player ini at every start (`ApplyPackageOverrides`). Why: a K3-type jam (one-way, never recovered) would
end E4 with nothing learned, the heal path PASSED K5a/b/d (1.1-1.8 s), and E2 run 7 had 10 min with it on and 0 false
resets. `EosRedundant` stays 0 (K5c FAIL; it also doubles relay traffic). The code default and the template stay 0.
Added to E4's oracle (not gating for S-2pc; they decide the code default):
- G1: both `[Eos]` lines say `jam guard 1` (else the run did not test the guard: record, no verdict on it).
- G2: every bridge `[jam]` line is followed by `RELAYED`/`DIRECT` (Established) within 5 s, and the game logs no more
  than one link down per reset. A reset with no recovery in 5 s = guard FAIL.
- G3: report `jamResets` per bridge and whether a link down in the game log coincides with one.
`EosJamGuard`'s code default becomes 1 only on E4 PASS with G1 and G2 holding.

**E4 run 1** (2026-12-08, package AC4Coop-73655e3-e4: ASI 4a1f1425, bridge be07e38b, launcher cfb84846; the owner hosts,
a friend joins from another network; the guest's logs only, plus the host's game folder): **FAIL** (a guest crash).
- Link: host bridge RELAYED (host NAT Strict), guest bridge reports DIRECT; rtt ~129 ms; guest `downs=0` while connected;
  every host link down = the guest crashing (779.9 s) or quitting (1132 s). The owner: "ship syncing is good".
- G1 PASS (both `[Eos]` lines `jam guard 1`; the guest's old ini got it from `overrides.ini`). G2/G3: one host `[jam]`
  reset, 4 s after the guest's quit (`interrupted`, then `left (closed)`): no live link, so no verdict; 0 false resets.
- **Settings drift:** both copies' existing inis (from earlier kits) had 7 unverified features on: ReplicaDie=2,
  FighterType=1, HiredSync=1, PeerShipDeck=1, PuppetOverlay=1, PuppetBlendLerp=1, SmokeSync=1 (`[Config] *` lines).
  The run tested those, not the shipped set. Combat ("quite jank"): host `missing40=18 replicaNoBody=32 pairFail=370`;
  guest's puppet of the host matched the host's played action 3.3 % (host's puppet of the guest 76.4 %).
- **Crash** (guest, boarding a ship together, 656.6 s): read of 0x4C at 0x009FF6B0 (sub_9FF640, `mov edi,[edi+4Ch]`),
  job thread, via sub_59BD50 -> sub_A014A0 -> sub_A00FD0 (our observe-only collect hook passes it through) -> sub_A00470.
  The statechart's list (+0x10) held 0x0A69FB70, a stack slot of another worker that was idle in the dump: two threads
  ran the same statechart, which has no lock (sub_A00FD0 only queues when its busy count > 0). In the same millisecond
  two `replica dies as its owner` (ReplicaDie=2, `engine::npc::Kill` -> SetLife(-1) -> sub_A014A0 death event) ran on
  two workers (tid 14520, 2972). UNVERIFIED that Kill's delivery is the second thread; it is the only engine statechart
  write of ours in that window.
- Amendment (before E4 run 2): `e4.overrides` also pins those 7 keys to their code defaults (0).
- Dump follow-up: the stale entry 0x0A69FB70 lies in the stack of thread #17 = tid 0xB9C (2972), the thread that logged
  `replica dies as its owner 01000030` at 656.625 (cdb `~*e kv`, stack index checked against the crash thread #22 =
  0x3F24 at 0x0AD4xxxx). The job that crashed is `UpdateCoordinatorMultiThreaded` (sub_59BD50, registered in sub_6626C0
  at 0x00662C48), which takes the coordinator's own lock (sub_D587F0(this+0x16C)); every Kill path (ReplicaDie 0, 1, 2:
  SetLife(-1) -> sub_A014A0) runs on a guard's own update without it, so pinning ReplicaDie=0 does not remove the race.
- Fix: `[Coop] CoordGate` (v2/engine/coordgate.*, default 0): hooks 0x0059BD50 / 0x0059BCA0; Guards=2 death, take and
  release steps (owned.cpp, 8 sites) back off for one update while a coordinator update runs; a coordinator waits for a
  step already inside (<= 2 ms, then runs: `timeouts`). No lock is held while waiting.
- **Pre-registered (2026-12-09, before its first run): CG run 1** = S-kills-own -AsShipped, DevTools build of this
  change, `-Extra Coop.ReplicaDie=2, Coop.CoordGate=1`. PASS iff: CG1 S-kills-own PASS (its own oracle, unchanged);
  CG2 0 crash contexts; CG3 both copies log `[Own] coordinator gate on` and a last `[Stats] coordgate` line with
  coordRuns > 0 and entered > 0. Reported, not judged: deferred, waits, timeouts, waitMaxUs (whether overlaps occur on
  one PC). It cannot show the race is gone (it was seen once in ~11 min); E4 run 2 with CoordGate=1 is the field check.
- **CG run 1 (2026-12-09, DevTools ASI 51fa2dcc, commit 25b3e5a, logs 16804 host / 31696 guest): FAIL** on CG1.
  S-kills-own FAIL: V=False (GH 0/0), K1=False (the judge prints K1 = k1 and V), K2 True, C5 True (0 overlapping keys),
  L=False (S-link L4: clock |offset| p95 3707 us, bar 2000; L1-L3, L5, L6 True). CG1 could not pass as registered:
  with -AsShipped, OwnNear=1 makes the GH case impossible (lesson 117; flags-2026-12-06 marked the same run INVALID).
  That was my registration error, and the FAIL stands. CG2 True: no `AC4Coop_crashctx_*` and no dump. CG3 True: both
  copies log `[Own] coordinator gate on`; last `[Stats] coordgate`: host entered 10, coordRuns 384959; guest entered
  22, coordRuns 383596. Reported: deferred 0, forced 0, waits 0, timeouts 0, waitMaxUs 0 on both (no overlap on
  one PC in this run). Kills that qualified: HH, HG, GG x2 dead on both copies in 0.033-0.140 s.
- **Amendment (2026-12-09, before CG run 2):** CG run 2 = CG run 1 plus `Coop.OwnNear=0` in -Extra (the GH case
  can happen); DevTools build with SpawnGapMs (default 1500, the same spawn timing) and the ActMatch stale skip.
  CG1-CG3 unchanged.
- **CG run 2 (2026-12-09, DevTools e354f468, commit 956bedd, logs 27988 host / 8272 guest): INVALID** (S-kills-own
  V=False, GH 0/0 again; L True with L4 p95 59 us; K2 True; C5 True). The rig's GH guard 00000019 went to the
  guest by `transfer 00000019 -> peer 1 (engagement claim)` at 185.672 s (OwnCombat, shipped 1), before the guest's
  kill, so the judge filed that kill as GG. Under the shipped flags GH cannot happen either (an attack claims the guard
  first). CG2 True (no crash context, no dump). CG3 True: host entered 6, coordRuns 346385; guest entered 22, coordRuns
  345585; deferred, forced, waits and timeouts 0 on both. Kills that qualified: HH, HG, GG x2 dead on both copies in
  0.032-0.178 s.
- **Amendment (2026-12-09, before CG run 3):** CG run 3 = S-kills-own without -AsShipped (its pinned keys, the run 8
  PASS configuration, kills-own-2026-11-29.md) with `-Extra Coop.CoordGate=1`. CG1-CG3 unchanged.
- Combat jank, E4 run 1 host log 1512 (2026-12-09 reading):
  - Missing guards: 20 replicas announced at 196.6 s got bodies at one per 1.5 s (replica40 0, 2, 5, 9, 12, 15, 19, 20
    per 5 s; 30 s in all). Each build lands ~50 ms after its fire (`[Spawn] fire` 199.281 -> `replica built` 199.328),
    so spawnlib's gap (v1 kGapMs 1500, no reason recorded) is the whole wait. At ~252 s the engine freed bodies of
    both roles at once (area unload as the host boarded; the mod handed its own over, `transfer ... unloaded here`), and
    the rebuild ran at the same rate. Knob: `[Coop] SpawnGapMs` (default 1500 = v1; one build still in flight at a time).
  - Puppet action match: the host's ctx 10 (guest on foot) 58.7 % is an artifact. While the link was live it was
    2249/2517 = 89.4 %; 1317 frames scored after the guest crashed (782-797 s, `poses=0 tx=0`) matched 1. All contexts
    live: ctx 4 98.9 %, 6 99.3 %, 9 90.4 %, 25 98.6 %, 8 73.7 % (n 57). [ActMatch] now skips frames with no pose for
    >= 400 ms (DriveState::stale); the puppet's drive is unchanged.
- **Pre-registered (2026-12-09, before its first run): SG run 1** = S-rebody -Arm 1, DevTools build with SpawnGapMs,
  `Coop.SpawnGapMs=200` added to its keys. PASS iff: SG1 S-rebody PASS (its own oracle, unchanged); SG2 0 crash
  contexts; SG3 every copy's last `[Stats] replicas` line has timeouts=0 and submitFail=0, and built = fired. Reported,
  not judged: fired, and the least time between two `[Spawn] fire` lines. One PC rarely builds many replicas at once, so
  this shows a 200 ms gap is safe for the builds it makes, not the 20-guard case; E4 run 2 is the field check.
- **SG run 1 (2026-12-09, DevTools e354f468, commit 956bedd, logs 28276 host / 17280 guest): FAIL** on SG1: S-rebody
  FAIL on L only (S-link L4: clock |offset| p95 3823 us, bar 2000; V, R1 (missing40 0, 0, 0), R2 (0 guest builds),
  C5 True). SG2 True (no crash context, no dump). SG3 True: host fired 5 built 5, timeouts 0, submitFail 0; guest 0/0.
  Reported: least fire-to-fire 0.265 s. L4: the joiner's offset sat at -3.3..-3.9 ms from 15 s to 120 s, then
  +0.04..+0.5 ms from 135 s (the samples' own median, not slew). CG run 1 failed L4 the same way (3707 us) and CG run 2
  passed it (59 us) on the same gate code, so L4 on one PC varies between runs; it was not met. Follow-up, not done:
  PeerClock's level is the median of all samples; offsets from the lowest-RTT samples carry the least frame-quantization
  asymmetry.
- **SG run 2 (registered 2026-12-09, before it ran):** SG run 1 repeated unchanged (same build, same keys, same
  SG1-SG3).
- **CG run 3 (2026-12-09, DevTools e354f468, logs 20356 host / 29400 guest): INVALID** (V=False, GH 0/0; L True,
  L4 p95 59 us; K2 True; C5 True). The pinned keys keep OwnCombat=1, so the engagement claim takes the GH guard first
  here too: S-kills-own's GH case cannot happen in the current code, whichever keys (its PASS, run 8 of 2026-11-29,
  predates the engagement claim). CG2 True; CG3 True (host entered 9, coordRuns 309208; guest entered 23, coordRuns
  303899; 0 deferred / forced / waits / timeouts). Kills that qualified: HH, HG, GG x2 on both copies.
- **SG run 2 (2026-12-09, logs 29420 host / 20996 guest): INVALID** (the host lost no NetIds to the guest in B;
  R1 True, R2 False: the guest built 2 replicas in C; L True, L4 p95 71 us; C5 True). SG2 True; SG3 True (host fired 4
  built 4, guest fired 2 built 2, timeouts and submitFail 0). Least fire-to-fire 0.234 s.
- **Verdict for both flags (2026-12-09): UNVERIFIED.** CG1 and SG1 never passed: 1 FAIL (L4) + 2 INVALID for CG,
  1 FAIL (L4) + 1 INVALID for SG, from rig causes that do not depend on these flags. Measured over 5 runs on one PC:
  0 crash contexts; the gate active (coordRuns 300k+ per copy per run) with 0 waits; 11 spawnlib builds at 0.23-0.27 s
  gaps with 0 timeouts and 0 submit failures. Code defaults stay CoordGate=0 and SpawnGapMs=1500. The E4 test package
  sets CoordGate=1 and SpawnGapMs=200 through overrides.ini (as EosJamGuard), and E4 run 2 is their field check: the
  boarding-together crash gone (0 crash contexts with a boarding together), and on the host `missing40` back to 0 within
  10 s after a replica wave (vs 30 s in run 1). Open: S-kills-own needs a GH case the engagement claim cannot pre-empt
  (the guest's kill must land before it engages).
- **Rig change + amendment (2026-12-09, before CG run 4):** in CG run 2 the guest log shows
  `engage 00000019 by our focus` at 179.531 s, 6 s before the GH kill: after HG the guest is in a fight, and walking up
  to the GH guard made it the guest's focus. kills_own_rig.ps1 now runs HH, GH, HG, GG (was HH, HG, GH, GG). GH kills
  from where the guest stands (`Pick -Stay`: lifehit takes any entity address), before the guest has fought.
  kills_own_judge.py is unchanged (it files a kill by the role at kill time, not by order). CG run 4 = S-kills-own with
  its pinned keys and `-Extra Coop.CoordGate=1`, DevTools e354f468. CG1-CG3 unchanged. If GH is still 0/0 with an
  `engage ... by our hit` before the guest's death line, the lethal hit itself claims first: then S-kills-own's GH needs
  the claim off for that one hit, and the run stays INVALID.
- **CG run 4 (2026-12-09, DevTools e354f468, commit 956bedd + the rig change, logs 10104 host / 25012 guest): PASS.**
  CG1: S-kills-own PASS (V, K1, K2, C5, L all True; L4 p95 62 us); cases HH, GH, HG, GG 1/1 each. GH: the guest kills
  0000001A (replica there), the owner applies 36 -> 0 (kill) +0.022 s, dead on the guest +0.099 s and the host +0.055 s.
  CG2: no crash context, no dump. CG3: both copies log `[Own] coordinator gate on`; last `[Stats] coordgate`: host
  entered 18, coordRuns 688364; guest entered 47, coordRuns 674992; 0 deferred / forced / waits / timeouts.
  CoordGate=1 does no harm to the kill paths on one PC. It does not show the race is gone (no overlap occurred here: 0
  waits), so the code default stays 0, and E4 run 2 (the package sets it to 1) is still the field check.

## E4 runbook (two machines, the owner and a friend on different networks)
1. Both: unzip the same `AC4Coop-<commit>-e4.zip` (`tools/package.ps1 -Overrides tools/two_machine/e4.overrides
   -Tag e4`) anywhere and run `AC4CoopLauncher.exe`; it must show "Supported game build".
2. Host: the Host tab, a server name, Listed, 2 players, HOST AND PLAY. The 6-character code is in the game's title.
3. Friend: the Browse tab, Refresh (a new game shows up about 20 s after the host's game reaches the title), select it,
   JOIN. Or the Join by code tab with the host's code.
4. Play at least 20 minutes together: meet, on foot with guards, at sea with AI ships.
5. Both: the launcher's Advanced section, Save logs; the zip on the Desktop goes to the owner.
6. Judge: `py -3.14 tools/two_machine_judge.py <host zip> <guest zip>`. PASS = every S-2pc gating check
   (`docs/v2/evidence/two-machine.md`); C3 reports `EOS DIRECT` or `EOS RELAYED` (EOS does not expose the partner's
   address, so "different networks" is the testers' statement, recorded with the run).

## E4 run 1 combat numbers re-read (2026-12-09, logs host 1512, guest 28540 from AC4Coop-Logs-Guest-20261208-2100.zip)
- **"Guest's puppet of the host matched 3.3 %" was one 5 s window, not the run.** It is the guest's last [ActMatch]
  line (655.453 s, 1 s before its crash: ctx 4, 10/297). The whole run on the guest: ctx 4 13102/13516 = 96.9 %,
  ctx 6 94.0 %, ctx 9 91.7 %, ctx 25 98.9 %, ctx 10 / 30 / 31 / 7 / 8 100 % (n 607 / 312 / 68 / 19 / 50); 5 windows of
  204 below 80 %. In that window the host's action had no alias: `[Pose] pup ... rx=FFFFFFFF` from 650.688 s (the
  action's +8 reads 0xFFFFFFFF; the host's own `[Pose] self ... alias=FFFFFFFF` at host 772-780 s, ctx 4). The same
  alias-less stretch (~18 s, ctx 4, ~10 s after the boarding crew's last kill) is in 4 local S-board-real runs of
  2026-12-08 (logs 16960, 28920, 22796, 29920): the end of a boarding. No alias lookup can play it, so the partner's body
  holds its last action there. Not combat. `[ActMatch]` now reports these frames as `rxNone` (still scored).
- **pairFail=370 is the missing bodies counted again.** `Pair()` runs every 250 ms (owned.cpp kBindUs) and counts one
  pairFail per remote NetId with no loose body to take: 20 bodiless NetIds x 20 calls a 5 s period = 400. The host's
  series tracks replicaNoBody exactly (20 -> 368, 15 -> 309, 9 -> 186, 1 -> 56; 20 -> 380/400 at 426-471 s). It is the
  replica-wave delay (SpawnGapMs), not a pairing fault.
- wave_judge.py on the E4 logs (the field baseline): host first fire 199.281 s, 20 fired / 20 built in 60 s, 15th built
  +21.19 s, missing40 <= 1 at +27.5 s, fire-to-fire 1.500 s, timeouts 2; guest 24 fired / 13 built, timeouts 1.

## S-wave (pre-registered 2026-12-09, before its first run): SpawnGapMs against a real wave on one PC
SG runs 1-2 built 4-5 replicas each; no one-PC run had a wave. `[Dev] ReplicaWave=1` (DevTools; the joiner pairs and
announces none of its own bodies) makes the joiner build a replica for every host guard within 40 m at the boot spot
(~20). `tools/scenarios/S-wave.ps1 -Gap 200|1500`, judged by `tools/wave_judge.py` (self-test PASS; its docstring
holds V, W1-W3). PASS iff L, C, V, W1 (15th build <= 10 s after the first fire), W2 (timeouts 0, submitFail 0), W3
(missing40 <= 1 within 15 s). `-Gap 1500` is the control and must fail W1. Credit for SpawnGapMs=200 on one PC: gap 200
PASS and gap 1500 W1 False. A default change to 200 needs that credit; E4 run 2 stays the field check.

S-wave run 3 (2026-12-10, amendment 1, DevTools 2d83e5c9 at 8b6cc63, bridge 62a28f77): gap 1500 (host 30984, joiner
25624) **CONTROL OK** (V True, W1 False: 15th build +21.16 s; W2 True, W3 False; L True, C True). Gap 200 (host 11392,
joiner 15164): **FAIL on L only** (L3 3 recovered drops, L5, L6): V True, W1 True (15th build +3.01 s), W2 True, W3 True,
C True. The drop was not the wave: the bodies were built by ~142 s at a 60 Hz tick; ~15 s later both bridges' loops
stopped at the same wall time, 8194 / 8515 ms (`[stats] loops=1`, 17:18:46-54), then twice ~2.7 s, while both games ticked
at 60 Hz (maxUs <= 1.3 ms); the game link went silent 8.6 s and rejoined. Shorter bridge stalls (1.2-2.1 s, mostly just
after connecting) are in 4 of today's 14 bridge logs. Cause UNKNOWN; 9357c1b adds `[slow]` lines (per-step ms of any
loop pass over 250 ms). Run 4 (gap 200 again) is a rerun with a stated cause: an outage outside what the gap changes.
S-wave run 4 (gap 200, DevTools 68e5dabc at 9357c1b, bridge d3aa80ac; host 4868, joiner 31160): **PASS** (V, W1 +3.01 s,
W2, W3, C, L: S-link L1-L6, L4 p95 30 us). **SpawnGapMs=200 credited on one PC** (run 4 PASS, run 3 control W1 False):
code default and shipped ini 200 from 2026-12-10; E4 run 2 stays the field check. `[slow]` lines in run 4: only the
lobby create / join at start (host 6377 ms, joiner 1744 ms; before any game traffic); no mid-session stall recurred.

## CB run 1 (pre-registered 2026-12-09, before it ran): CoordGate in a boarding battle with ReplicaDie=2
E4 run 1's crash came at a boarding with ReplicaDie=2 kills; CG runs 1-4 were on foot in Havana (0 waits). CB run 1 =
`S-capture -Extra Coop.CoordGate=1,Coop.ReplicaDie=2` (the rig kills every fighter within 30 m of the host after the
boarding; S-capture runs 8-9 PASS). PASS iff CB1 S-capture PASS (its own oracle, unchanged), CB2 0 crash contexts and no
dump, CB3 both copies log `[Own] coordinator gate on`. Reported, not judged: each copy's last `[Stats] coordgate` line
(entered, deferred, waits) and the guest's replica deaths. A PASS with waits 0 shows no harm in that set-up, not the race
fixed; waits > 0 with no crash would be the first sign of the gate holding a real overlap.

S-wave runs 1-2 (DevTools 5fd61f19, commit 821791f): gap 1500 (host 15848, joiner 3740) and gap 200 (host 19524,
joiner 25660) both V False: 0 fires, so neither run had a wave. Both FAIL (L4 too: p95 2391 / 2625 us, ClockLowRtt was
0); the control is INVALID. Cause: the join drop (below), not the gap. The joiner's guard session started at 110.6 s,
after the host had announced its 21 NetIds (108 s): annRx=21 but entries=0, so no NetId to build a replica for.
Amendment 1 (2026-12-09, before run 3): S-wave adds `Coop.OwnJoinResync=1`, and only after S-join credits it
(join-2026-12-09.md), and `Net.ClockLowRtt=1` (runs 1-2 failed L4 on the one-PC clock bias; clock verdict 2: the low-rtt level
holds it under 600 us; the code default stays 0). V, W1-W3 and the control rule are unchanged.

CB run 1 result (DevTools 5fd61f19, host 10588, guest 1416): **FAIL** (CB1). S-capture VALID, K1-K3 True (boarded
state 24, K3 capped at the engine max), C True, L False: L4 p95 3564 us (ClockLowRtt was 0) and L6 False (both copies
logged a world reload, gen 3, at 150-155 s, after the boarding; S-capture's oracle has no reload exception and none is
applied after the fact). CB2 PASS (0 crash contexts, no dump). CB3 PASS (gate on, both copies). Reported: coordgate host
entered 87 deferred 0 waits 0, guest entered 410 deferred 0 waits 0, coordRuns 2.35 M / 2.08 M; replica deaths
(die copy/held/clip/timeout/replay) host 9/8/1/0/1, guest 1/1/0/0/0. Reading: no crash and no wait in a boarding battle
with ReplicaDie=2 kills: no harm, not the race fixed (the gate never had to hold).

## The join drop (2026-12-09): why E4 run 1 doubled the guards
A copy whose world loads after the link is up (the joiner in E4 run 1; on one PC either copy) starts its guard session late. `owned.cpp` Peers() resets the table at
session start, and `owners.cpp` Table::OnEvent refuses events while self is none, so the host's join resync (its
announces at peer up and its owner grants) is gone. The joiner then loads the same guards, finds no NetId for them and
announces its own: two NetIds per guard, each copy building a replica of the other's.
- E4 run 1: guest 28540 session at 51.8 s with annRx 22 already counted, entries 0-3, then alloc 20 at 76.8 s; host 1512
  annRx 20 at 196.8 s, missing40 20 -> 0 over 35 s as it built 20 replicas of guards it already owned (owner40 21 +
  replica40 20, entries 43).
- One PC, S-kills-own (host 26392, guest 4904): the same, guest alloc 20 at +15 s, host entries 41 for 21 guards.
- The 2 s pairing grace cannot catch it: the joiner's bodies have no NetId to pair with.
`[Coop] OwnJoinResync` (default 0): at its session start a copy sends `kOwnHello` (event 49, no payload) to every live
peer; a copy that gets one sends its join resync again to the sender (Table::PeerUp: our owner grants; our NetIds'
announces). Pre-registration and runs: `docs/v2/evidence/join-2026-12-09.md`.

# S-2pc: the two-machine test (pre-registered 2026-12-05, before run 1)

The first run of v2 on two PCs: the host on one machine, the guest on another, joined by the lobby code over the
internet (the O6/O7 gate of `docs/v2/ARCHITECTURE.md`). Everything before ran two copies on one PC.

## What runs
- The build: the Release ASI of the kit (`tools/package_2pc.ps1`, from the shipped package of the same commit).
- The ini: the shipped template with `[Net] Mode=host` (host) or `Mode=join` (guest), plus two helpers that passed their
  own tests, so two people can find each other: `[Coop] PartnerMarker=1` (the partner on the HUD and maps) and
  `RegroupKey=117` (F6 goes to the partner). Nothing else differs from the shipped ini (`PropCacheGuard=1` is shipped).
- The guest joins with F8 (the host's code copied to the clipboard) or `[Net] JoinCode=`.
- The humans follow `tools/two_machine/TWO-MACHINE-TEST.txt` (about 30 min: meet, on foot with guards, at sea with AI
  ships, fast travel), then each runs `2PC-COLLECT.bat`, which zips the session's log, crash files and dumps.

## Judge
`py -3.14 tools/two_machine_judge.py <host zip|dir|log> <guest zip|dir|log> [--min-minutes 20]`. The session log of
each side is its newest `phase1_log_*.txt` with `[Net] host:` (host) or `[Net] join:` (guest).

PASS iff every gating check holds:
- **B1** both logs name the same `[Build] asi=<sha256>` and `tree=clean`.
- **C1** the host logs `[Net] host: mode=host`, the guest `[Net] join: mode=join`.
- **C2** the host logs `[Net] peer <n> joined` (n >= 1) and the guest `[Net] peer 0 joined`.
- **L1** linked time: the guest's `[Stats] net peer=0 live=1` lines span >= `--min-minutes` (20). Shorter and
  nothing else failed: **INCOMPLETE**, not PASS.
- **L2** recovered link drops (a `[Net] link down peer n` later followed by `link up` for that peer), not inside a
  reload window of either copy (the L6R window: leave - 30 s .. in-world + 10 s, host time, `tools/link_l6_reload.py`):
  on each copy at most 1 per 10 linked minutes. (On one PC the bar was 0. Over the internet a burst of >= 500 ms
  silence can be the line, not the mod; v1's flapping was ~2300 per 10 min, which this bar still catches.)
- **L3** loss on each copy's last `[Stats] net` line for the partner: lost / (rx + lost) <= 2 %.
- **K1** clock: the guest's `offset=` values with `sync=1` (n >= 100): |offset - least-squares line over time| p95
  <= 2000 us. On two PCs the true offset is unknown; the line takes the clocks' drift, and the residual is the
  estimator's error.
- **P1** presence: `tools/link_l6_reload.py <host> <guest>` prints `L6R=True` (no 5 s stall of the partner's stream
  outside a reload window).
- **P2** reliable beats: both last `[Stats] presence` lines have `beatGaps=0`, and the copy that saw the other leave
  (`[Net] peer n left`, or a last `link down` that never came back) has `beatsIn` >= the other's last `beatsOut` - 6.
  If neither saw the other leave, both directions.
- **A1** each copy logs `[Avatar] puppet of peer n spawned` (the partner's body was built).
- **X1** no `AC4Coop_crashctx_<pid>_*.txt` of either session process and no `.dmp` in either bundle.

Reported, not gating:
- **C3** the address the guest joined (from `[Lobby] JoinCode ... -> host` or `join by code ... -> host`): internet
  (public) or LAN (private, loopback, 100.64/10). **Only an internet run passes the two-machine gate**; a LAN run is
  labelled `(LAN)`. The host's `[Lobby] host verdict=` (OK, PUBLIC, NO_UPNP, DOUBLE_NAT, CGNAT, NO_STUN).
- **K2** RTT median and p95 (the guest's `rtt=`).
- **Coverage:** reloads on each copy; the guards in the ownership table (`[Stats] owned entries` max); AI ships (host
  `tracked` max, guest `bound` max); the partner's Jackdaw (`[Stats] peership builds`); naval relays (guest `toHost`,
  host `applied`); weather and time followed (guest `applied`); boarding lines. These say what the session exercised.
- The humans' answers to the questions at the end of the guide (the owner's look).

## Local dry run (this PC, before handing the kit over)
`tools/scenarios/S-2pc-local.ps1`: two copies on this PC with the kit's host and guest inis (the guest's set after the
host read its own), the guest joining by the host's LAN code: arm `code` through `JoinCode=`, arm `f8` with the code
on the clipboard and F8 pressed in the guest's window. PASS iff the judge passes with `--min-minutes 10` (13 min held after the join) and C3 says
LAN. It tests the kit, the join path and the judge, not the internet.

## Amendments (each before the runs it applies to; earlier verdicts stand)
- **Amendment 1 (2026-12-05, after dry run try 2, before try 3 and before two-machine run 1).** P1: each copy's log
  is cut at its final link down that never came back (the partner quitting at the end of the session) before
  `link_l6_reload.py` judges it. Reason: try 2 arm `code` failed P1 only on the host's two 5 s windows at 837 s and
  842 s, after the guest quit (link down 830.969 s, `peer 1 left` 840.469 s): the guide's own quit order, not a stall.
  A crash is still X1, a freeze shows in L1 and the humans' answers. The judge's mutation checks still catch 10 of 10.
- **Kit change for try 3:** the guest ini has `JoinCode=F8` (not a code, so the guest stays idle until F8). With an
  empty `JoinCode` the guest falls back to `PeerIP=127.0.0.1`: in try 2 arm `f8` it joined the same-PC host by itself and
  F8 was refused 4 of 4 ("already connected to a host"); on two PCs it would have sent its HELLOs to itself.

- **Amendment 2 (2026-12-06, before dry try 4 and before two-machine run 1; checks and bars unchanged).**
  - Dry try 3 (2026-12-05, arm f8, the owner played the guest) was not recorded here. The host crashed at 0x00681AED
    (AnimNode_Dispatch with a null +0x114 / +0x118 target; commit 297a9f5 added `ActionNullGuard`). Verdict FAIL (X1),
    numbers lost.
  - Session 1's inis add `ActionNullGuard=1` to the helpers. It is the guard against that crash; its null exits are
    reported.
  - The kit's session 1 runs the gated test, judged as above from the session-1 zips.
  - A session 2 follows on the same kit (`2PC-2-*.bat`, inis `*-ALL.ini`), with every player-facing feature on, as
    the owner's all-on ini of 2026-12-06. It is judged by the same judge, reported only, never the gate. The humans'
    answers to its items a-p are the owner's look.
  - The bats are now `2PC-1-HOST.bat` / `2PC-1-GUEST.bat` (session 1) and `2PC-2-*` (session 2).
  - The current defaults hold since S-sea-defaults run 10 PASS (2026-12-06): `Forts`, `DeadListenerGuard`,
    `NavalMaxMirror`, `PeerShipLook` and `FortCapture` are 1.
  - Local dry try 4: `S-2pc-local -Arm f8 -Session 1` and `-Arm code -Session 2` on the new kit. Session 1 PASSes iff
    the judge passes with `--min-minutes 10` and C3 says LAN; session 2 is reported.

- **Kit names (2026-12-06, the owner: "name the files more clearly and simply"; no check changed).** The kit is
  `AC4Coop-CoopTest-<commit>`. Its bats are `Test1-Host.bat` / `Test1-Guest.bat` (session 1), `Test2-*` (session 2),
  `Check-Connection.bat` and `Collect-Logs.bat`. The guide is `HOW-TO-TEST.txt` ("test 1 / test 2" for sessions 1 /
  2), the log zips are `AC4Coop-Logs-Host|Guest-<date>.zip`, and the release README is dropped from the kit.

- **Amendment 3 (2026-12-06, after two-machine run 1, before its fix's test; the judge unchanged).** Run 1's guest
  never built the host's body because its host time stood still (below). The fix is `[Net] JoinerClock=1` (8cb80b0).
  Its test, `S-clock`, runs on this PC: `S-2pc-local -Arm code -Session 1` on a kit of 8cb80b0 with the DevTools ASI and
  the guest's ini `[Net] ClockSkewSec=232833` (run 1's offset: the guest's clock that far ahead of the host's).
  - Arm C (control, `JoinerClock=0` on the guest): it must reproduce run 1. Valid iff the guest logs
    `[Avatar] first pose` and no `[Avatar] puppet of peer 0 spawned`, and every `[Stats] avatar peer=0` sample of the
    guest is `ext`. Else the test cannot see the bug and arm F's verdict is INVALID. 5 min.
  - Arm F (`JoinerClock=1` on the guest): PASS iff the judge's A1, P1, P2, L3 and X1 are True, the guest logs
    `[Net] host clock synced`, and of the summed `how hold/lin/spl/step/ext` samples of `[Stats] avatar` lines,
    lin + spl >= 50 % on each side (the guest's of peer 0, the host's of peer 1; run 1: guest ext 8327 of 8327, host
    hold 12600 of 12600). 13 min (the judge's `--min-minutes 10`); its last line is reported, K1 included.

- **Amendment 4 (2026-12-06 night, after S-clock arm C was INVALID, before its rerun; checks and bars unchanged).**
  Both arms run `S-2pc-local -Arm f8` (the guest reaches the world, then F8 joins, as in run 1), on the kit and DevTools
  ASI of the commit that moves the clock to `v2/net/hostclock.h`. Arm C 5 min, arm F 13 min, the same checks as
  amendment 3.

- **Amendment 5 (2026-12-07, after S-clock arm F try 1, before try 2; checks unchanged).** Try 1 is INVALID by procedure.
  The guest got the control's pid (16980), and S-2pc-local read the control's old log of that name: its
  `[Tick] in world` sent F8 at 5 s, before the world loaded, so it was not run 1's order. S-2pc-local now only reads a log
  written since that process started. Arm C (try 2, F8 after the world, ended by the owner after ~1.5 linked min) stands
  VALID.

## Runs
| run | date | sides | verdict | numbers |
|---|---|---|---|---|
| dry try 1 (queue50) | 2026-12-05 | this PC, kit 164ddd9 | not run | the kit's `preflight.ps1` did not parse (`$mode:`), so setup stopped before a game started; fixed 82a372c (every kit script now parses) |
| dry try 2 `code` (queue51) | 2026-12-05 | this PC, kit 82a372c | **FAIL** (P1) | joined by the LAN code (JoinCode -> 10.2.0.2:47801); B1, C1, C2, L1 13.6 min, L2 0 drops, L3 0 lost of 52906 / 61758, K1 p95 13 us (n 164), P2, A1, X1 pass; P1 2 stalls, both after the guest quit (amendment 1). The judge with amendment 1 on the same zip: PASS (LAN), information only. Host verdict **NO_STUN**: this PC's internet goes through ProtonVPN (10.2.0.2), no UPnP gateway answered and STUN got no answer, so this PC cannot host over the internet while the VPN is connected |
| dry try 2 `f8` (queue51) | 2026-12-05 | this PC, kit 82a372c | **FAIL** (not joined by F8) | the guest joined 127.0.0.1:47801 from `PeerIP` by itself (empty `JoinCode`); F8 pressed 4 times with the window in front, each refused "already connected to a host" (kit change above) |
| dry try 4 session 1 `f8` | 2026-12-06 21:38 | this PC, kit d54a375 (ASI f6ff45bd) | **stopped** (no verdict) | the owner closed both copies ~15 s after the guest reached the world ("no need for dry run"); B1 both f6ff45bd / d54a375 clean, X1 0 crash files |
| dry try 4 session 2 `code` | 2026-12-06 21:39 | this PC, kit d54a375 | **stopped** (no verdict) | closed by the owner after 0.3 linked min: C1, C2 (joined 10.2.0.2:47801, LAN), L3 0 lost of 430 / 390, clock offset -8..18 us, X1 0; host verdict NO_STUN (no STUN answer on this PC) |
| run 1 (Radmin) | 2026-12-06 | the owner hosts (Ethernet + Radmin 26.113.208.88), a friend joins by the Radmin code 39RX-0P5T-Q78S; kit d54a375 (ASI f6ff45bd both) | **FAIL** (K1, P1, P2, A1) | the guest used test 2's ini, the host test 1's. B1, C1, C2, X1 pass; L1 4.3 min; L2 / L3 0 lost (host rx 16904, guest rx 16732); RTT 81.5 ms; K1 n 30 < 100 (drift -57.9 us/s); P1 82 stalls. **Cause of A1 (found from the logs):** the guest PC's clock read 232833 s ahead of the host's (offset -232832.8 s). Before the clock sync the guest took its own clock as host time; the clamp that keeps host time from running back then held it at that reading (every guest line from 261.95 s to 407 s says `host 394372977932 us`). So the guest's `hostNow - firstRxUs` stayed 0 < 1 s and it never built the host's body (first pose 261.95 s, spawns 0, spawnFails 0, samples ext 8327 of 8327), and its poses all bore one stamp, so the host's body of the guest held one pose (hold 12600 of 12600; built 15 times, each removed 20 s after the guest's link went). On one PC both copies read one QPC, so no earlier run could show it. **Early drops (UNVERIFIED cause):** in 7 tries 21 s apart (guest 63-240 s) the guest got 3-4 host packets, then none for 0.5 s (link down, left; on the host each try lasted ~2.1 s, with no stats line inside it to show its tx); no drop counter of the mod moved; from 261.86 s on 0 loss. The guest PC's firewall or the Radmin tunnel is the lead, not checked |
| S-clock arm C (control) | 2026-12-06 22:38 | this PC, kit cbd1292 + DevTools ASI b9289e70 (8cb80b0), guest `ClockSkewSec=232833`, `JoinerClock=0`, 5 min | **INVALID** (the bug not reproduced) | the skew took (guest offset -232832.999985 s) but the guest's host time ran (162858.5 -> 162898.9 s): arm `code` joins at boot, so the clock synced before any module read host time; run 1's guest joined by F8 after it was in the world, when its modules had read its own clock as host time for minutes. Guest first pose 42.16 s, puppet spawned 51.20 s; samples guest spl 2262 of 2298, host spl 1885 of 1892; judge L1 (5 min) and K1 (n 17) not met, A1 P1 P2 L3 X1 pass. Arm F not run: the owner stopped the testing ("I'll take your word"). A valid control needs `-Arm f8` with a wait in the world before F8. **JoinerClock is untested** |
| JoinerClock offline (unit tests) | 2026-12-06 night | `v2/tests` (`test_hostclock.cpp`, the clock logic moved to `v2/net/hostclock.h`), no game | **PASS** (offline only) | run 1's clocks replayed: guest 232832.8 s ahead, 260 s of unsynced reads, then the sync. Without JoinerClock host time stood still for 150 s and sat 232 k s ahead of the host's (the bug reproduced: the negative control). With it, the first read after the sync equals the host's time and runs 150 s in 150 s. Also checked: the joiner starts at 600 s and steps forward (not counted), a rejoin keeps the offset, a step back < 1 s is held and > 1 s taken and counted, the host is unchanged. All 95 tests, 2758 checks, 0 failed. **Not a game test:** net.cpp's use of it is built but not run, and no two-copy run with a skewed clock has passed |

JoinerClock audit (static, 2026-12-06 night, v2/sync + v2/dev, 170 `HostNowUs()` calls in 19 files): the normal JoinerClock
case is a step forward at the first sync. That makes stamps from before it read as old, so they count as stale or gone,
which is correct, and deadline timers fire early. A step back (taken only when it is over 1 s, which needs a host PC up
less than 600 s plus the guest's time in its game) can hold deadline timers for up to the step's size. The deadlines are:
avatar `retryAtUs` / `gearAtUs` / `g_wornNextUs`, combat `gs_loudNextUs` / `gp_pfsNextUs`, forts `nextUs`, guards
`releaseAtUs`, owned `unloadAtUs` / `trackUntilUs` / `dropAtUs`. METHOD: grep for `AtUs|UntilUs|NextUs|nextUs|deadline` in
comparisons. COVERED: v2/sync, v2/dev. Not checked: comparisons written with other names.
| S-clock arm C try 2 (control, F8) | 2026-12-07 | this PC, kit 217fb89 + DevTools ASI 534b7e6c, guest `ClockSkewSec=232833`, `JoinerClock=0` | **VALID** (run 1 reproduced) | the guest in the world, then F8 (joined 45.95 s): its host time stood still (`host 400329438252 us` from then on); first pose 45.97 s, puppet spawned 0; guest samples ext 5186 of 5186, host hold 4827 of 4827 (run 1's signature). Ended by the owner after ~1.5 linked min |
| S-clock arm F try 1 | 2026-12-07 | same, `JoinerClock=1` | **INVALID** (procedure, amendment 5) | F8 at 5 s from a reused pid's old log |
| S-clock arm F try 2 | 2026-12-07 | same, `JoinerClock=1` | **PASS** on every amendment-3 check, run cut to 1.8 linked min by the owner ("fix works"; 13 min planned) | in world 37.66 s, F8 joined 43.70 s, `host clock synced: offset -232833000000 us (was -399993964141)`, first pose 43.72 s, puppet spawned 50.14 s. A1, P1 (0 stalls), P2 (105/105, 104/104, 0 gaps), L3 (0 lost of 10979 / 12330), X1 (0 crashes) True; S1 True; lin+spl host 0.998 (6058 of 6071), guest 0.999 (6138 of 6144); 0 steps back. Not met, from the cut length only: L1 1.8 min (bar 10), K1 n 22 (bar 100; residual p95 15 us) |

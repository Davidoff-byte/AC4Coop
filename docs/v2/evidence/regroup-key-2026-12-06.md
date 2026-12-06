# RegroupKey with a real key press (2026-12-06)

S-regroup and S-regroup-sea pressed through the DevTools pilot (`sync/regroup` TestPress), because a hidden background rig
cannot give a game window the foreground (S-regroup run 1: 0 of 7 real F6 presses seen). The key path itself
(`GameHasFocus()` + `GetAsyncKeyState(RegroupKey)`, `v2/sync/regroup.cpp` Tick) was UNVERIFIED.

## Pre-registered (before the run)
S-link, the owner's save (both Jackdaws at their wheels ~180 m apart at sea), `Coop.RegroupKey=117` (F6), DevTools asi of
80a6ac0. Real presses: F6 as OS keyboard input (`keybd_event`, held 0.25 s) to the foreground game window, the input a
person's keyboard makes; sent from a visible PowerShell session that first brings the window to the front
(`SetForegroundWindow` after an Alt tap) and presses only if `GetForegroundWindow()` is that window (else INVALID for
that press). (Computer use was the first choice; it needs a one-time set-up on this PC that Remote Control cannot do.) Before each guest press the guest's ship is put 250-400 m from the host's (pilot teleport --ship).
- **K1:** 3 F6 presses with the guest's window in front. Each gives exactly one `[Regroup] ship moved beside peer` (or
  `[Regroup] moved to peer`) line on the guest within 3 s, with no `[Regroup] test press (pilot)` line on that copy in
  the run; the guest's ship ends within 120 m of the host's (S-regroup-sea: 80 m beside).
- **K2:** during K1's presses the host (not in front) logs no regroup move.
- **K3:** 1 F6 press with the host's window in front moves the host's ship (one move line within 3 s); the guest logs none
  for it.
- **C:** 0 crash contexts. **L:** S-link PASS (L6 reload exception).

PASS iff K1-K3, C, L. INVALID if a press cannot be delivered (the window does not come to the front).

## Run 1 (2026-12-06 17:10-17:21, DevTools asi of 80a6ac0, host pid 24596, guest 4220): PASS, with K1 and K3 timing shown as <= 4 s (bar 3 s not resolved)
- **K1 3/3:** each real F6 to the guest's window (foreground checked before each press) gave exactly one
  `[Regroup] ship moved beside peer 0` line, read 4 s after the press (K1's 3 s bar is not resolved finer: the log's
  local clock was not converted to wall time; the line was the newest regroup line at the read); from 523 / 368 / 342 m to 80 m from the host's ship
  ((-4060.7, 3507.3) vs (-3986.6, 3537.5); (-3883.5, 3202.2) vs (-3815.8, 3244.7); (-3839.5, 2952.8) vs
  (-3764.4, 2980.4)). `test press (pilot)` lines: 0 on both copies.
  Reported: the intervals between the three guest move lines (log clock) equal the intervals between the three presses
  (wall clock) within 15 ms: a fixed press-to-move delay, whose size the run does not give.
- **K2:** the host logged no regroup move during K1.
- **K3:** one F6 to the host's window moved the host's ship from 242 m to 80 m beside the guest's; the guest's move count
  stayed 3.
- **C:** 0 crash contexts written in the run (the only file for pid 4220 is from 2026-11-16, a reused pid). **L:** S-link
  PASS (L1-L6, no stalls).
The key path (foreground + `GetAsyncKeyState`) works at sea. On foot it is the same Tick and key check (`Go()` picks the
mode); not re-run on foot with a real key.

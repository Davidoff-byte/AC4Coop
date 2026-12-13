# S-sea-ai (phase 4a, docs/v2/design/phase4-sea.md): the host's AI ships on the guest. Runs S-link with the shipped
# config plus Coop.AiShips=1 from the Havana boot save beside sea_ai_rig.ps1 (both copies fast travel to the sea point
# north of Havana, 60 s warm-up, 240 s measured), then judges phase S with tools\ship_judge.py.
# Pre-registered 2026-11-30, before the first run:
#   V   context valid: both copies at sea (the rig's check), and >= 1 host ship within 1 km of the guest at some stats line
#   A1  jitter: on the guest, bound hulls have <= 1 % of frames over 15 m/s^2 in S (v1 s15: 0.25 %; an awake 60 fps v1 run
#       gave 6.68 %)
#   A2  identity: of the host ships within 1 km of the guest, >= 90 % bound (mean over S's stats lines), and the bound
#       hull at host time t within 1.0 m (mean) of the host ship at t - AiShipDelayMs (paired "[Ship] track" lines)
#   A3  no guest-only ships: 0 local hulls within 1 km that no host ship is bound to, at every stats line in S
#   L   S-link PASS, with the L6 reload exception (tools\link_l6_reload.py)
#   Not in this slice: keel in the water (local water is 4a's next piece) and the 10 min alive bar (S is 5 min of 7).
#  -Traffic (the negative control for A3): Coop.GuestShipTraffic=1, so the guest keeps its own naval spawns. C0: at least
#   one guest-only hull within 1 km at some stats line in S (else the area has no naval spawns and A3 measures nothing).
#  Choreography v2 (2026-11-30, after runs 1-2, both INVALID: one copy's map never opened, the host in run 1 and the
#   guest in run 2): a copy still not at sea after the route goes into the water 30 m from the other's sea position.
#   V's "at sea" then means at the sea point, not at the helm. Every check unchanged.
#  Choreography v3 (2026-11-30, after run 3, INVALID: the host was the one in the water and tracked 0 ships, so naval
#   traffic needs the host at its helm): the guest's window is activated before the route; only the guest may go into
#   the water; V also needs the host at the helm (the route's AT SEA, not the fallback). Every other check unchanged.
#  -GuestFirst (2026-11-30, before run 17): the crash 0x0134E162 regression context. Runs 9, 11 and 15 crashed the guest
#   0.6-0.9 s after its first replay build, each time with the guest alone at sea while the host was still loading (its
#   route had failed once). With -GuestFirst the rig routes the guest alone, waits 45 s, then routes the host. Every check
#   unchanged. Extra, pre-registered: G1 = the guest has >= 1 "[Spawn] ship built" line and no crash context (the rig
#   reaching phase E). A crash there is the regression. Not reaching phase E for another reason is INVALID.
#  G1 at-sea (2026-11-30, before run 28, after run 27: no crash, but INVALID because the guest's ship had drifted to
#   x -4737, west of the rig's box edge -4700): G1 counts the guest at sea when the rig printed "guest at sea first: yes"
#   and the later position is within x -5000..-4300, y 2300..2700. Run 27 stays INVALID as judged. FAIL unchanged.
#  Arm v4 (2026-11-30, before run 26): runs 21-25 all G1 FAIL (21 with the lock alone; 22-25 probes without it). Run 25's
#   probe on the context getter found our puppet build never sets the context, so its handlers use the stale one left
#   by the engine's last apply (our replay ship in every record). Coop.BuildLock=1 now also clears the context pointer
#   0x02AC3798 for our build and restores it after (engine/buildlock). Same G1 and the same claim rule: 2 valid
#   -GuestFirst runs with G1 PASS (the arms without the clear: 10 contexts, 10 crashes: runs 9, 11, 15, 19-25).
#   Recorded, not judged: "[Stats] buildlock ... ctxWasSet" (our builds that found a stale context).
#  Arm v3 (2026-11-30, before run 21): runs 19 and 20 (-GuestFirst, route v5) both reached the context and both crashed
#   at 0x0134E162: G1 FAIL twice, so private specs are not the fix. Run 20's frame chain puts the fault inside our puppet
#   build (ASI -> EntityBuilder 0x005FAC00), and in all 5 crash records the binding context's entity is the replay ship
#   built 0.3-0.9 s before (the EntityBuilder context at 0x04DF1EF8 is one process-wide struct). Arm 1 also sets
#   Coop.BuildLock=1 (engine/buildlock); -NoBuildLock runs the arm of runs 16-20. G1 unchanged per run; the fix is
#   claimed only after 2 valid -GuestFirst runs both G1 PASS (the arm without it crashed in 5 of 5 such contexts).
#   Recorded, not judged: the guest's last "[Stats] buildlock" line.
#  Route v5 (2026-11-30, before run 19, after run 17 INVALID: the guest's open-loop map moves stopped at (238,636), 13 units
#   off the fast-travel point, three times, and its map stayed open, pausing it for the run): tools\sea_route.ps1 steers the
#   map cursor by OCR of its "(x,y)" label and closes a map left open; with -GuestFirst the guest's retries come before the
#   45 s wait. G1's context check tightened: INVALID also unless the rig prints "guest at sea first: yes" (the guest at
#   sea before the host's route starts, which is the context runs 9, 11 and 15 crashed in). FAIL is unchanged.
#  A1 bar revised (2026-11-30, before run 16; the owner left the call to me: "u choose"): bound hulls no jerkier than the
#   host's natural engine ships over the same S window, same corrected metric ("natural jitter ... prevTick" on the host).
#   Run 14: ours 2.32 %, natural 3.42 %; the 1 % bar came from v1 at 30 fps and sits below the game's own ships at 60 fps.
#   Runs 1-15 stay as judged; the judge still prints whether 1 % was met.
#  A1 metric corrected (2026-11-30, before run 14; runs 1-13 stay as judged): run 13 showed the hull read at a frame's
#   start is exactly the previous frame's write (residual 0 on 60196 reads), while A1 paired it with the current tick's
#   time, so every uneven 60 fps frame time counted as acceleration: the host's own engine-driven ships scored 17.10 %
#   under that pairing (our written curve 2.06 %, our hulls 19.00 %). A1 now pairs each read with its write's tick time
#   ("[Stats] ships guest ... jitter" carries it; the old pairing is in "[Stats] shipdiag"). Bar unchanged (<= 1 %).
#   Recorded, not judged: the host's natural ships under both pairings ("natural jitter ... prevTick"), and every
#   guest-only hull within 1 km ("[Ship] guest-only hull", run 13 had one unbound hull on every line).
#  Telemetry note (2026-11-30, before run 11, after run 10 judged FAIL A1 21.56 %, A2 mean 1.50 m, A3 2-3): "[Ship] track"
#   lines now carry the tick's host time on both copies (the drive's sample time), and the host prints only ships it
#   streamed in its last cycle (a ship past the radius is now gone at once; before, it stayed tracked 10 s with no records
#   and its guest hull froze, which is what run 10's 17-18 large pairs per ship were). Every check unchanged.
#  Choreography v4 (2026-11-30, after run 7, FAIL with V True: the guest's route failed twice and the water fallback left it
#   no naval traffic, so the replay library stayed empty): a missing copy gets up to 2 retries alone, each after activating
#   its window and two B taps (sea_ai_rig.ps1). Every check unchanged.
#  Arm v2 (2026-11-30, after run 4, INVALID: the guest declined its 14 naval spawns and had 0 hulls to bind, so A2 cannot
#   pass under the decline without the ship replay v1 shipped with it): arm 1 also sets Coop.ShipReplay=1 (engine/spawnlib
#   ship path). Every check unchanged. -NoReplay runs the earlier arm. Recorded, not judged: the guest's last
#   "[Stats] shipreplay" line (fired, built, classMiss, ownerSwap miss, redirFail, timeouts).
#   tools\scenarios\S-sea-ai.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> [-Traffic] [-NoReplay]
#   Havana save of runs 1-4 and 7 on: D:\AC4-RE\saves\havana-checkpoint-20261129-070951 (runs 5-6 used
#   saves-437-20261123-havana-start, which this install shows as "damaged saved game": INVALID, never in world).
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [switch]$Traffic,
  [switch]$NoReplay,
  [switch]$GuestFirst,
  [switch]$NoBuildLock,
  [int]$Minutes = 12,
  [string[]]$Extra = @(),
  [string]$Out = $(Join-Path $env:TEMP 'sseaai'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_ai_rig.ps1')`"", '-Repo', "`"$repo`"", '-GuestFirst', "$([int]$GuestFirst.IsPresent)") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.AiShips=1', "Coop.GuestShipTraffic=$([int]$Traffic.IsPresent)", "Coop.ShipReplay=$([int](-not $NoReplay -and -not $Traffic))", "Coop.BuildLock=$([int](-not $NoBuildLock))", 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set ($set + $Extra)
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-sea-ai FAIL (no S-link roles)'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$s = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase S at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
$e = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase E at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
"replay (recorded): $(Select-String -Path $lj -SimpleMatch '[Stats] shipreplay' | Select-Object -Last 1 | ForEach-Object { $_.Line })"
"buildlock (recorded): $(Select-String -Path $lj -SimpleMatch '[Stats] buildlock' | Select-Object -Last 1 | ForEach-Object { $_.Line })"
if ($GuestFirst) {   # judged before the phase check (run 19: the guest's crash stopped the rig, and the INVALID line hid G1's FAIL)
  $built = @(Select-String -Path $lj -SimpleMatch '[Spawn] ship built').Count
  $crash = @(Get-ChildItem $GameDir -Filter "AC4Coop_crashctx_$($m.Matches[0].Groups[2].Value)_*.txt" -ErrorAction SilentlyContinue).Count
  # G1 at-sea (2026-11-30, before run 28; run 27 stays INVALID as judged): the guest sits at its helm for ~90 s before the
  # rig's position check and its ship drifts west (run 26 x -4694, run 27 -4737, box edge -4700), so for G1 "at sea" is
  # the rig's "guest at sea first" check (taken right after the guest's route) plus no "at sea guest: no" east of -5000.
  # FAIL (a crash context) unchanged.
  $gw = [regex]::Match("$rigOut", 'at sea guest: (yes|no) pos=\(([-\d.]+), ([-\d.]+)')
  $gAtSea = $gw.Success -and ($gw.Groups[1].Value -eq 'yes' -or ([double]$gw.Groups[2].Value -gt -5000 -and [double]$gw.Groups[2].Value -lt -4300 -and [double]$gw.Groups[3].Value -gt 2300 -and [double]$gw.Groups[3].Value -lt 2700))
  $gFirst = "$rigOut" -match 'guest at sea first: yes'   # rig v5, pre-registered before run 19
  "G1: guest at sea $gAtSea, first $gFirst, guest ship builds $built, guest crash contexts $crash -> $(if ($crash -gt 0) { 'FAIL' } elseif (-not $gAtSea -or -not $gFirst -or $built -lt 1) { 'INVALID' } else { 'PASS' })"
}
if (-not $s.Success -or -not $e.Success) { 'S-sea-ai INVALID (the rig did not reach phases S and E)'; return }
$j = @(& py -3.14 (Join-Path $tools 'ship_judge.py') $lh $lj $s.Groups[2].Value $e.Groups[2].Value $s.Groups[1].Value $e.Groups[1].Value 400 $rigLog)
$j
$jl = "$($j | Select-Object -Last 1)"
function Flag($n) { [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.V = Flag 'V'
if ($Traffic) { $r.C0 = Flag 'C0' } else { foreach ($n in 'A1', 'A2', 'A3') { $r[$n] = Flag $n } }
"S-sea-ai$(if ($Traffic) { ' control' }) L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea, or no host ship near the guest)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-sea-ai$(if ($Traffic) { ' control' }) " + $verdict

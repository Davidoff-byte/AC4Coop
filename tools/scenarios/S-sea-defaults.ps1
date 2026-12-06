# S-sea-defaults: the soak that decides the defaults of the sea and world flags. Pre-registered 2026-12-01, before its
# first run. D1 (the decision rule): if this scenario PASSes, the code defaults and the shipped ini become PeerShip=1,
# ShipReplaySettleMs=15000, Naval=1, Boarding=1, WorldTime=1, WorldWeather=1 (each also needs its own scenario's PASS
# first: S-sea-ghost, S-sea-aboard run 6 for the replay settle, S-naval, S-board, S-world, the soak's W). The 4b-2 deck /
# water / sails flags and PvpShips stay 0 (not in this run).
# S-link (-Minutes 55) from the Havana boot save with exactly those six keys set, Dev.WeatherCycleSec=600,
# Dev.NavalTestHitSec=60 (8 %), Dev.NavalAiHitSec=60, beside sea_aboard_rig.ps1 -SoakSec 1800 (the S-sea-aboard
# choreography: sails, turns, three cycles) and its three fast travels. Judged with tools\aboard_judge.py (phases S, F,
# E), tools\naval_judge.py (phase S) and tools\worldtime_judge.py (whole logs):
#   C  0 crash contexts;  L  S-link PASS with the L6 reload exception, up to phase F (S-sea-aboard amendment 3);  V  at sea
#   F  three fast travels confirmed, the traveller's world reloaded, both alive
#   P1 ghost present >= 90 % of in-range lines on both copies;  P2 ghost jitter <= max(1 %, own Jackdaws);  P4 ghost vs
#      its sender x,y mean <= 1 m;  R  each copy has the other's ghost again after the travels
#   W  weather: the guest's preset equals the host's on >= 90 % of lines outside 120 s after a change, all changes followed
#   N1 N2 N3 N5  as S-naval (relay, damage, mirror, AI -> guest)
#   T2 time of day: the guest within 0.05 h of the host's last value on >= 95 % of >= 20 stats lines
#   Reported, not judged: P3 (ghost steps), N4 (cripple / sink events), T1 (no jumps in this run).
#   Amendment 1 (2026-12-01, before run 1; checks unchanged): the rig waits 120 s (-EWaitSec) between the last travel and
#   phase E. S-sea-soak run 2's R: after the guest's last travel the host had no live AI ship spec to build a ghost from
#   for 90+ s (spawnlib noSpec, found from its logs); a rebuild needs the game's naval traffic to spawn one.
#   Amendment 2 (2026-12-01, before run 1; checks unchanged): also Coop.NavNullGuard=1, and D1 adds NavNullGuard=1 to
#   the flips. S-ship-remove arm 0 crashed at 0x01A64ADA (a ship's navigation handler reading a null SSrvNavigation +0xEC
#   right after the guest's replay fired; S-sea-aboard run 1 too): the guard returns 0 there (the handler's own skip).
#   Its null exits are reported.
#   Amendment 3 (2026-12-01, before run 1; checks and D1 unchanged): also Coop.PropCacheGuard=1 (crash 0x00539D6E: the NPC
#   prop release's cached component is resolved again on each state-4 call), reported only (its count), not in D1.
#   Run 1 (213abb3 build D4D9D1EF): FAIL on P1 only: the ghost was present on 1.00 of the in-range lines on both copies,
#   but the ships were in range on 59 of 357 lines (bar: half): the guest raises sail for 60 s each cycle and sailed
#   off. Every other check PASS (L, C, V, F, P2, P4, R, W 0.98, N1-N3, N5, T2 462/473); 0 crash contexts in 55 min.
#   Amendment 4 (before run 2; checks and bars unchanged): the rig's turns alternate host / guest (-GuestTurns), so both
#   ships circle near the start; the guest's sail steps stay.
#   Run 2 (bf7e1d1 build B037B676): FAIL on P1 (in range on 164 of 357 lines), N5 (10 of 14 AI test hits applied: the
#   attacking AI ship had no bound hull on the guest and Apply refused a hit without an attacker) and T2 (437 of 473:
#   the guest corrected only beyond 0.05 h, the bar itself, so drift between corrections read 0.052-0.07). PASS: L, C,
#   V, F, P2, P4, R, W, N1-N3 (2122 of 2137); 0 crash contexts. For run 3, bars unchanged: the code takes an AI hit with
#   no local attacker (the event's own data, +0x156) and corrects time beyond 0.02 h; amendment 5: the guest
#   fast-travels back to the sea point every 600 s of S (-RegroupSec 600; not in its last 2 min).
#   Run 3 (ba096b0 build 2BBBF18C): FAIL on L (L6: map pauses of failed travels, no reload to excuse them), F (ft2: the
#   host's map cursor label unreadable, no travel), P1 (host 0.85 of 159 in-range lines: the engine unspawned the host's
#   ghost at 973-997 m, 15 rebuilds), R (the host's ghost absent at the end: the host stayed 1.5 km off after ft2). PASS:
#   V, P2, P4, W 0.97, N1-N3, N5, T2 464/469. Printed C=False: 3 crash contexts from 2026-11-25 of a reused pid (7404),
#   not this run's; none written in it.
#   Amendment 6 (before run 4; bars unchanged): (a) the rig's sea_route steers on from where the last pulse should have
#   put the cursor while an icon hides the label (run 3's frames: the label's last digits under an icon, OCR empty), and
#   reads the label as near-white pixels only (the icon is yellow: 3 of 4 saved failing frames read again), and checks every
#   confirm by the map's own exit hint 4 s later (still open: closed at once; S-shipfire run 1's frame check left a map
#   open 56 s); (b) -Follow replaces the fixed
#   turns and the regroup travels: every 10 s one ship (alternating) steers toward the other beyond 200 m, else circles; (c)
#   C counts only crash contexts written during the run (as S-boot B5 already did).
#   Run 4 (5f6c781 build F9102076): FAIL, crash: the host crashed at 0x00520FFC in ft2 (SetGlobalMatrixInternal on the
#   guest's body, built 2 km away after the guest's ft1; its component list, entity +0x60, was null by then). Before that
#   the host's AI ships fired at the guest's ghost unprovoked (aiOnGhost 91 in 7 min, the host's own hull untouched) and
#   the relay sank the guest at 507 s; no ghost on either copy after that (P1 in range on 48 / 47 lines). -Follow held the
#   ships 77-430 m apart while both floated.
#   Amendment 7 (before run 5; bars unchanged; code fixes in the build): the partner's body is kept within 800 m (built
#   within 700 m) and a body whose component list is gone is forgotten without an engine call; an AI ship's hit on a
#   partner's ghost is relayed only while that partner has hit that ship within 180 s. Reported: aiGated, farDrops.
#   Amendment 8 (before run 5; bars unchanged): with -Follow the rig checks each copy's player frames every 10 s and taps B
#   on a copy stalled 20 s (S-shipfire run 2: the host sat in a menu 6 min of S, its tick stopped; B closed it).
#   Run 5 (12715fd build F482A1CB): FAIL, crash: the host at 0x0052111C, S+930 s: the guest's test hit on AI ship 00800001,
#   which had just sunk and gone, was applied (pvp Apply -> sub_64A020 -> EventListenerFor -> the component lookup on a
#   cleared list). Before it the host's ghost of the guest was built and destroyed by the engine 3 times (811-925 m).
#   Amendment 9 (before run 6; bars unchanged; code in the build): every engine call on a ship, tower or body we did not just
#   build checks npc::Alive (its handle decodes to it and its component list is set); a ghost build is asked within 750 m.
#   Run 6 (2ae74ca build CBB78FEE): FAIL on L (L6: the guest stalled 651-677 s, no reload) and P1 (in range on 157 / 155 of
#   360 / 353 lines). PASS: C (0 crash contexts in 55 min), V, F, P2, P4, R, W 0.93, N1-N3, N5, T2 463/476. The host's AI
#   ships fired at the guest's ghost (aiOnGhost 220, 162 gated) and sank the host's own ship beside it (no ship at 1081 s,
#   the sink reload at 1089 s); the host had no ship at sea until its travel at 2216 s, which is P1's shortfall.
#   Amendment 10 (2026-12-01, before run 7; checks and bars unchanged): also Coop.GhostNeutral=1 (the AI ships' target filter
#   refuses a partner's ghost: S-ghostneutral run 4, AI hits on the ghost 16.3 -> 0.00/min), reported (its refused count);
#   D1 adds GhostNeutral=1 to the flips only if S-ghostneutral also PASSes (run 5, amendment 3). And the rig's watchdog taps
#   B after 2 s of stopped frames, checked every 2 s (was 20 s / 10 s; S-ghostneutral amendment 3: L6 failed on game menus
#   left open 20-30 s).
#   Run 7 (b64cbe8 build BA95B85C, 2026-12-05 03:48-04:32): FAIL on F and R only. PASS: L (L6 up to F: 4 of 4 stalls
#   excused), C (0 crash contexts), V, P1 (1.00 of 197 / 196 in-range lines, in range on more than half), P2, P4, W 0.98,
#   N1 16/17, N2 17/17, N3 1704/1718, N5 17/17, T2 495/499. AI hits on a ghost: 0 on both (GhostNeutral). The one game menu in
#   S was closed by the 2 s watchdog. F: ft2 (the host) never travelled: "map not open" 3 times. The host's frame command
#   wrote no frame from 03:50 on, and the host stalled at host log 2418-2428 s; ft1 and ft3 (the guest) travelled. R: the
#   host stayed ~1.7 km off the sea point, so neither copy had the other's ghost on its last line.
#   Amendment 11 (2026-12-05, before run 8; checks and bars unchanged): the rig retries a phase F travel once when its route
#   did not travel and the world did not reload (B to close a map or menu, 10 s, the route again).
#   Run 8 (b64cbe8 build BA95B85C, 2026-12-05 04:54-05:38): FAIL on P1 and N5 only. PASS: L (8 of 8 stalls excused), C,
#   V, F (3 of 3 travels, no retry needed), R, P2, P4, W 0.99, N1 6/6, N2, N3 663/666, N4 1/1, T2 482/488. AI hits on a
#   ghost: 0. Cause: at S+~130 s the host's ship sailed south past the guest into Havana's harbour (y 2325 -> 2149). Its
#   hull fell 12000 -> 9674 and its world reloaded at host log 514 s, 1.7 km away. The ships were then in range on 27 / 28
#   of ~360 lines (P1), and the AI test hits had no partner in range (N5: 2 sent, bar 5).
#   Amendment 12 (2026-12-05, before run 9; checks and bars unchanged): the rig keeps both ships off the coast. At each
#   follow step, a ship south of y 2350 is steered north first (the sea point is at y ~2450, the coast's guards at ~2270).
#   Run 9 (2026-12-05 05:41): stopped in S on the owner's word ("the soak run is unnecessary"); no verdict.
#   DECISION (2026-12-05, the owner's call, not a D1 PASS): the D1 flips (PeerShip=1, ShipReplaySettleMs=15000, Naval=1,
#   Boarding=1, WorldTime=1, WorldWeather=1, NavNullGuard=1) and GhostNeutral=1 (S-ghostneutral run 6 PASS) became the code
#   and shipped-ini defaults. Runs 7 and 8 between them passed every check (7: all but F / R; 8: F, R and all but P1 / N5),
#   with 0 crash contexts in 110 min. Every remaining failure was the rig's travel or steering.
#   Amendment 13 (2026-12-06, before run 10; checks and bars unchanged, one check added): a regression soak of the current
#   defaults, no decision rule. The run sets no Coop key: all of the keys above are code and shipped-ini defaults now, as
#   are PeerShipLook, NavalMaxMirror, FortCapture, Forts and DeadListenerGuard (default 1 since 2026-12-06). New check D:
#   both copies' "[Config]" lines read each of those 14 keys at its default (a key set by -Set would hide a broken one).
#   PASS iff every check above and D. A FAIL names its check; a non-rig failure goes to the owner with the flag behind it.
#   Run 10 (31dbea9 build 70FBC429, 2026-12-06 19:14-20:00): PASS, every check (D 14/14 keys at default); 0 crash contexts.
#   tools\scenarios\S-sea-defaults.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 55,
  [string]$Out = $(Join-Path $env:TEMP 'sseadefaults'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '1800', '-EWaitSec', '120', '-Follow') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
# amendment 13: no Coop key set (all defaults now); D below reads them from the logs
$want = [ordered]@{ PeerShip = 1; ShipReplaySettleMs = 15000; Naval = 1; Boarding = 1; WorldTime = 1; WorldWeather = 1; NavNullGuard = 1; PropCacheGuard = 1; GhostNeutral = 1;
                    PeerShipLook = 1; NavalMaxMirror = 1; FortCapture = 1; Forts = 1; DeadListenerGuard = 1 }
$set = @('Dev.WeatherCycleSec=600', 'Dev.NavalTestHitSec=60', 'Dev.NavalAiHitSec=60', 'Pilot.KeepFocus=1')
# the rig waits for any two copies in the world: if S-link cannot start (the shared rig taken by another session's run),
# stop it at once, or it would drive that run's copies (2026-12-01, S-ghoststealth run 1's first try)
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-sea-defaults FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
function PhaseLines($name) { [regex]::Match("$($rigOut | Where-Object { $_ -like "phase $name at*" })", 'guestLogLine (\d+) hostLogLine (\d+)') }
$s = PhaseLines 'S'; $f = PhaseLines 'F'; $e = PhaseLines 'E'
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6a = $lh; $l6b = $lj
  if ($f.Success) {
    $l6a = Join-Path $env:TEMP 'sseadefaults_l6_host.txt'; $l6b = Join-Path $env:TEMP 'sseadefaults_l6_guest.txt'
    Get-Content $lh -TotalCount ([int]$f.Groups[2].Value) | Set-Content $l6a -Encoding utf8
    Get-Content $lj -TotalCount ([int]$f.Groups[1].Value) | Set-Content $l6b -Encoding utf8
  }
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $l6a $l6b); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$d = $true
foreach ($p in $lh, $lj) {
  $lines = @(Get-Content $p -TotalCount 3000)
  foreach ($k in $want.Keys) {
    $c = $lines | Select-String "\[Config\] . \[Coop\] $k=(-?\d+)" | Select-Object -First 1
    $v = if ($c) { [int]$c.Matches[0].Groups[1].Value } else { $null }
    if ($v -ne $want[$k]) { $d = $false; "D $(Split-Path $p -Leaf): $k=$v (want $($want[$k]))" }
  }
}
$r.D = $d
$r.V = ("$rigOut" -match 'at sea host: yes') -and ("$rigOut" -match 'at sea guest: yes')
$ft = @($rigOut | Where-Object { $_ -match '^ft\d ' })
$r.F = ($ft.Count -eq 3) -and -not ($ft | Where-Object { $_ -notmatch 'confirmed True' -or $_ -notmatch 'both alive True' -or ([regex]::Match($_, 'reloads (\d+) -> (\d+)') | ForEach-Object { [int]$_.Groups[2].Value -le [int]$_.Groups[1].Value }) })
if (-not $s.Success -or -not $f.Success -or -not $e.Success) {
  "S-sea-defaults L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-sea-defaults FAIL (crash context)' } else { 'S-sea-defaults INVALID (the rig did not reach phases S, F and E)' }
  return
}
$ja = @(& py -3.14 (Join-Path $tools 'aboard_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $e.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value $e.Groups[1].Value 250)
$ja
$jl = "$($ja | Select-Object -Last 1)"
foreach ($n in 'P1', 'P2', 'P4', 'R', 'W') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$jn = @(& py -3.14 (Join-Path $tools 'naval_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value)
$jn
$jl = "$($jn | Select-Object -Last 1)"
foreach ($n in 'N1', 'N2', 'N3', 'N5') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$jt = @(& py -3.14 (Join-Path $tools 'worldtime_judge.py') $lh $lj)
$jt
$r['T2'] = [regex]::Match("$($jt | Select-Object -Last 1)", '\bT2=(\w+)').Groups[1].Value -eq 'True'
"S-sea-defaults L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-sea-defaults " + $verdict

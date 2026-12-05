# S-forts ([Coop] Forts: each player's hits on a naval fort's towers land on the other copy). Pre-registered 2026-12-01,
# before its first run. S-link with Coop.PeerShip=1, Coop.ShipReplaySettleMs=15000, Coop.Forts=1, Dev.FortTestHitSec=3
# (the host posts a DamageTower hit of 10 % of max by its own Jackdaw on the live tower with the lowest max within 1 km,
# every 3 s, once the guest's ghost has been within 1 km for 20 s), from the Havana boot save, beside forts_rig.ps1:
# both copies to the sea point (sea_route), then each Jackdaw teleported to 700 m north of the naval fort found by the
# scouting run (docs/v2/design/forts.md s4: the fort's centre (-6452.6, 797.0), FortRange 500 m, 8 towers; park: host
# (-6524, 1471), guest 60 m east), W 60 s, S 600 s with no inputs.
# Judged with tools\forts_judge.py (host S..F, guest S..F):
#   V   at the fort: the same fort (its FortTowerManager) in both copies' census within 5 m, towers tracked on both
#   T1  capture: >= 90 % of the host's dev hits (>= 8) seen by its own handler detour and sent within 1 s (same volley)
#   T2  replay: >= 90 % of the host's sent hits (>= 8) replayed ok on the guest within 2 s (same volley)
#   T3  health: at the last track sample in S, every tower tracked on both copies has the same health (<= 1 % of max) and
#       >= 1 was hit on both
#   T4  destroyed: the fort's FortIsDestroyed (FortTowerManager +0x83) is 1 on both copies at the end of S, every matched
#       tower disabled on both
#   N0  control: the guest's towers stay at max until its first replay (>= 1 sample)
#   C   0 crash contexts;  L  S-link PASS with the L6 reload exception
#   Reported, not judged: replays without a ghost, the fort's range flag, whether the 1,000,000-health tower falls by
#   itself once the other seven are down (the dev test hits the lowest max first).
#   Run 1 (ab8fea3 build AED83BF6): FAIL on C (and so L, T1-T4). The guest crashed at 0x009FF6B3 (sub_9FF640, a
#   statechart container walk on a freed object; edi 0xCCCCCCCC) at S+85 s, while it was killing replica NPCs by the
#   host's ship (00000020/21/24 "hit on replica .. amount 50", then dead): the family of S-sea-ai run 4 (2026-11-30, a
#   guest, no fort code). Before it: V held (the same fort and 8 towers on both), 4/4 dev hits captured and sent, 4/4
#   replayed on the guest (lag 6 ms), N0 held (240 guest samples at max before its first replay). Only 4 hits: the dev
#   test's gate (the partner's ghost within 1 km for 20 s) opened at S+71 s, the ghost being built ~2 min after arrival.
#   Amendment 1 (before run 2; bars unchanged): Dev.FortTestHitSec 3 -> 1 and S 600 -> 300 s (the towers fall within
#   ~2 min of the gate, less exposure to the replica crash); the judge's census regex accepts the "friendly" field of
#   the capture build, which run 2 uses (FortCapture stays 0 here).
#   Run 2 (48825c3 build 6AC649A7, amendment 1): FAIL on T1-T4 only, with 0 dev hits: L, C (no crash), A, V and N0
#   held. The dev test's gate (the partner's ghost within 1 km for 20 s) never opened: the host's ghost of the guest's
#   Jackdaw was rebuilt 75 times (lost 74, destroyed at ~46 m; a PeerShip matter, not forts).
#   Amendment 2 (before run 3; bars unchanged): the dev test starts 30 s after the host's census first sees towers (the
#   guest's ship arrives ~16 s after the host's); a replay with no ghost lands without an attacker (since ab8fea3).
#   Run 3 (e41b4e6 build 27348120, amendment 2): FAIL on T2 17/19, T3 and T4: L, C, A, V, T1 19/19 and N0 held, and the 7
#   normal towers fell on both copies with the same health (0, disabled). The guest's Jackdaw drifted ~550 m north in
#   5 min and its copy unloaded the towers (census 0 from ~1.29 km), so its last 2 replays (the 1,000,000 tower, whose
#   dev hits began 1 s after the 7th fell) found no tower; the host drifted too. FortIsDestroyed stayed 0 on both (the
#   core tower). 79 of 82 replays landed with no ghost (PeerShip churn), which the no-attacker path carried.
#   Amendment 3 (before run 4; bars unchanged): the rig keeps each ship within 80 m of its park point (teleports back,
#   checked every 10 s in W and S); the dev test hits a core tower (max >= 100,000) only 60 s after it is the last one
#   standing, to report whether the engine fells it by itself.
#   Run 4 (49ac4a5 build 63BFACFB, amendment 3): FAIL on T4 only: L, C, A, V, T1 8/8, T2 8/8 (lag 9 ms), T3 (8 towers,
#   max |dh| 0) and N0 held; 78/78 hits sent and replayed in the run. Both copies' census lost the fort's manager and all
#   8 towers within ~6 s of the 7th normal tower's fall (host: last hit 334.2 s, towers seen 335.6 s, none 340.7 s;
#   guest: last replay 328.3 s, seen 329.0 s, none 334.0 s), with the ships kept within ~250 m of their park points
#   (~900 m from the fort); FortIsDestroyed was never seen 1 (5 s census), so T4 as written cannot see the engine's end
#   of the naval fight.
#   Amendment 4 (before run 5): T4 reads the engine's end as either FortIsDestroyed 1 or the fort's manager leaving the
#   world within 1 km of the copy's own ship, both watched every tick by the build (judge header); both copies within
#   30 s of each other, every normal tower disabled on both (the core tower is reported, it leaves with the fort).
#   tools\scenarios\S-forts.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 20,
  [double]$ParkX = -6524, [double]$ParkY = 1471,
  [string]$Out = $(Join-Path $env:TEMP 'sforts'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'forts_rig.ps1')`"", '-Repo', "`"$repo`"", '-LockTag', "`"$Asi`"",
  '-ParkX', "$ParkX", '-ParkY', "$ParkY", '-SoakSec', '300') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Forts=1', 'Dev.FortTestHitSec=1', 'Pilot.KeepFocus=1')
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set }
catch { if (-not $rig.HasExited) { $rig | Stop-Process -Force }; "$('S-forts') INVALID (S-link threw: $_)"; return }   # never leave the rig waiting
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-forts FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[Fort\] on|\[Pvp\] on' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
function PhaseLines($name) { [regex]::Match("$($rigOut | Where-Object { $_ -like "phase $name at*" })", 'guestLogLine (\d+) hostLogLine (\d+)') }
$s = PhaseLines 'S'; $f = PhaseLines 'F'
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$r.A = ("$rigOut" -match 'at fort host: yes') -and ("$rigOut" -match 'at fort guest: yes')
if (-not $s.Success -or -not $f.Success) {
  "S-forts L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-forts FAIL (crash context)' } else { 'S-forts INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'forts_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'V', 'T1', 'T2', 'T3', 'T4', 'N0') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-forts L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.A -or -not $r.V) { 'INVALID (not at the fort)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-forts " + $verdict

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
#   tools\scenarios\S-forts.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 24,
  [double]$ParkX = -6524, [double]$ParkY = 1471,
  [string]$Out = $(Join-Path $env:TEMP 'sforts'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'forts_rig.ps1')`"", '-Repo', "`"$repo`"",
  '-ParkX', "$ParkX", '-ParkY', "$ParkY", '-SoakSec', '600') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Forts=1', 'Dev.FortTestHitSec=3', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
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

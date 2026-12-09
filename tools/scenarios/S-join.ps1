# S-join ([Coop] OwnJoinResync: the copy whose guard session starts second drops the other's announces, and claims the
# same guards under its own NetIds; E4 run 1's doubled guards). Runs S-link from the Havana boot save with the shipped
# defaults plus Coop.OwnJoinResync=<Arm> and Net.ClockLowRtt=1 (the E4 kit value: the one-PC clock bias fails L4 for no join
# reason), no rig (both players at the boot spot, ~20 guards within 40 m), then judges
# both logs with tools\join_judge.py. Pre-registered 2026-12-09 (docs/v2/evidence/join-2026-12-09.md), before the first run:
#   (the late copy, host or joiner, is the one whose first [Stats] owned line at its session start counts annRx >= 15)
#   V   exactly one copy is late, and the early copy's last [Stats] owned line has alloc >= 15; else INVALID
#   J1  every late-copy [Stats] owned line in the 60 s after its session start has alloc <= 2
#   J2  every early-copy [Stats] owned line has entries - mine <= 5
#   J3  a late-copy [Stats] owned line within 30 s of its session start has replica40 >= 15
#   C   0 crash contexts from either copy
#   L   S-link PASS (with the L6 reload exception, tools\link_l6_reload.py)
#  Arm 0 is the negative control and must FAIL J1 (the S-kills-own and E4 baselines read alloc 20). OwnJoinResync is
#  credited only if arm 1 PASSes and arm 0 fails J1.
#   tools\scenarios\S-join.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 4,
  [string[]]$Extra = @(),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set ([string[]](@("Coop.OwnJoinResync=$Arm", 'Net.ClockLowRtt=1') + $Extra))
$link | Select-Object -Last 6
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-join FAIL (no S-link roles)'; return }
$hp = $m.Matches[0].Groups[1].Value; $gp = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hp.txt"; $lj = Join-Path $GameDir "phase1_log_$gp.txt"
$j = @(& py -3.14 (Join-Path $tools 'join_judge.py') $lh $lj)
$j
$jl = "$($j | Select-Object -Last 1)"
function Flag($n) { [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$crash = @(Get-ChildItem $GameDir -Filter "AC4Coop_crashctx_*" -ErrorAction SilentlyContinue | Where-Object { $_.Name -match "_($hp|$gp)_" })
$r.C = $crash.Count -eq 0
foreach ($n in 'V', 'J1', 'J2', 'J3') { $r[$n] = Flag $n }
"S-join arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L -or -not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (fewer than 15 host guards)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
if ($Arm -eq 0) {
  "S-join arm 0 " + $(if (-not $r.V) { 'CONTROL INVALID' } elseif ($r.J1) { 'CONTROL PASSED J1 (the stage cannot show the drop)' } else { 'CONTROL OK (J1 False)' }) + " / $verdict"
} else {
  "S-join arm 1 $verdict"
}

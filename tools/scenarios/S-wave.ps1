# S-wave ([Coop] SpawnGapMs, E4 run 1: 20 replicas announced together got bodies one per 1.5 s, 30 s in all). Runs S-link
# from the Havana boot save with [Dev] ReplicaWave=1 (DevTools: the joiner pairs and announces none of its own bodies, so
# every host guard within 40 m of it needs a replica build at once) and Coop.SpawnGapMs=<Gap>, no rig (both players stand
# at the boot spot, ~20 guards within 40 m), then judges the joiner's log with tools\wave_judge.py.
# Pre-registered 2026-12-09, before the first run:
#   V   the joiner logs the wave key and >= 15 spawn fires within 60 s of its first one; else INVALID
#   W1  the 15th replica built <= 10 s after the first fire
#   W2  the joiner's last [Stats] replicas line: timeouts=0, submitFail=0
#   W3  missing40 <= 1 on the joiner <= 15 s after the first fire
#   C   0 crash contexts from either copy
#   L   S-link PASS (with the L6 reload exception, tools\link_l6_reload.py)
#  -Gap 1500 (v1's gap, the code default) is the control and must FAIL W1 (at 1.5 s a build, 15 builds take >= 21 s); it
#  shows the stage makes a wave. SpawnGapMs=200 is credited on one PC only if -Gap 200 PASSes and -Gap 1500 fails W1.
#   tools\scenarios\S-wave.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Gap 200
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(200, 1500)][int]$Gap,
  [int]$Minutes = 4,
  [string[]]$Extra = @(),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set ([string[]](@('Dev.ReplicaWave=1', "Coop.SpawnGapMs=$Gap") + $Extra))
$link | Select-Object -Last 6
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-wave FAIL (no S-link roles)'; return }
$hp = $m.Matches[0].Groups[1].Value; $gp = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hp.txt"; $lj = Join-Path $GameDir "phase1_log_$gp.txt"
$j = @(& py -3.14 (Join-Path $tools 'wave_judge.py') $lj)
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
foreach ($n in 'V', 'W1', 'W2', 'W3') { $r[$n] = Flag $n }
"S-wave gap $Gap L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L -or -not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (no wave)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
if ($Gap -eq 1500) {
  "S-wave gap 1500 " + $(if (-not $r.V) { 'CONTROL INVALID (no wave)' } elseif ($r.W1) { 'CONTROL PASSED W1 (the stage cannot tell the gap)' } else { 'CONTROL OK (W1 False)' }) + " / $verdict"
} else {
  "S-wave gap 200 $verdict"
}

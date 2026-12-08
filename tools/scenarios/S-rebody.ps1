# S-rebody (docs/v2/design/coop-model.md 3A/3B identity; S-kills-own runs 4, 5, 8): a guard whose body one machine lost
# while the other keeps and owns it gets a body back on the first machine, under the same NetId. Runs S-link with
# Coop.Avatar=2, Coop.Guards=2, Coop.GuardKeyBind=1, Coop.ReplicaSpawn=1, Coop.OwnRebody=<Arm> from the Havana boot save
# beside rebody_rig.ps1 (A both at a soldier group, B the host ~70 m off, C the host back), then judges with
# tools\rebody_judge.py. Pre-registered 2026-11-29, before the first run:
#   V   the host lost >= 2 of its own NetIds to the guest in B ("unloaded here"); else INVALID
#   R1  every one of the last 3 "[Stats] owned" lines of C on the host has missing40 <= 1
#   R2  the guest builds <= 1 replica in C
#   C5  tools\own_overlap.py finds 0 keys owned on both copies at once
#   L   S-link PASS (with the reload exception of S-combat-own)
#  Arm 0 (OwnRebody=0) is the negative control and must FAIL R1 or R2 (S-kills-own run 8 showed both: the host's lost
#  NetId stayed bodiless, and the guest built 2 replicas for the host's new NetIds); the fix is credited only if arm 0
#  fails and arm 1 passes.
#   tools\scenarios\S-rebody.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
# The 3C keys this scenario's runs had at their old default 0 are pinned in -Set (2026-11-29, when OwnCombat, OwnConflict,
# ReplicaAliasKeep, ReplicaHold and OwnRebody went to default 1), so a rerun has the recorded runs' configuration.
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 8,
  [string[]]$Extra = @(),       # added 2026-12-09 (infrastructure, oracle unchanged): more ini keys, e.g. Coop.SpawnGapMs=200
  [string]$Out = $(Join-Path $env:TEMP 'srebody'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'rebody_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set (Add-OldDefaults ([string[]](@('Coop.Avatar=2', 'Coop.Guards=2', 'Coop.GuardKeyBind=1', 'Coop.ReplicaSpawn=1', "Coop.OwnRebody=$Arm", 'Coop.OwnCombat=0', 'Coop.OwnConflict=0', 'Coop.ReplicaAliasKeep=0', 'Coop.ReplicaHold=0', 'Pilot.KeepFocus=1') + $Extra)))
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-rebody FAIL (no S-link roles)'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
function Ph($x) { [regex]::Match("$($rigOut | Where-Object { $_ -like "phase $x at*" })", 'guestLogLine (\d+) hostLogLine (\d+)') }
$b = Ph 'B'; $c = Ph 'C'; $e = Ph 'E'
if (-not $b.Success -or -not $c.Success -or -not $e.Success) { 'S-rebody INVALID (the rig did not finish its phases)'; return }
$j = @(& py -3.14 (Join-Path $tools 'rebody_judge.py') $lh $lj $b.Groups[2].Value $c.Groups[2].Value $e.Groups[2].Value $c.Groups[1].Value $e.Groups[1].Value)
$j
$ov = @(& py -3.14 (Join-Path $tools 'own_overlap.py') $lh $lj); $ovRc = $LASTEXITCODE
$ov | Select-Object -First 3
$jl = "$($j | Select-Object -Last 1)"
function Flag($n) { [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
foreach ($n in 'V', 'R1', 'R2') { $r[$n] = Flag $n }
$r.C5 = $ovRc -eq 0
"S-rebody arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L) { 'FAIL' } elseif (-not $r.V) { 'INVALID (the host lost no guards to the guest)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-rebody arm $Arm " + $verdict

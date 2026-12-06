# S-kills-own (docs/v2/design/coop-model.md 3C: "kills of either player reach both copies"; R-own-6 requests, owner
# decides). Runs S-link with Coop.Avatar=2, Coop.Guards=2, Coop.GuardKeyBind=1, Coop.ReplicaSpawn=1, Coop.OwnCombat=1,
# Coop.OwnConflict=1, Coop.ReplicaAliasKeep=1 from the Havana boot save beside kills_own_rig.ps1 (one lethal pilot
# lifehit per case: HH host kills a host-owned soldier, GH guest kills a host-owned one, GG guest kills one it owns
# after provoking it, HG host kills one the guest owns), then judges the kill phase with tools\kills_own_judge.py.
# Pre-registered 2026-11-29, before the first run:
#   V   every case (HH, GH, GG, HG) has >= 1 kill that maps to a NetId with a body on both copies; else INVALID
#   K1  every such kill reads dead on both copies ("[Own] body K dead here", each copy's own scan) within 2 s of its
#       lethal lifehit, host time
#   K2  no killed NetId reads alive again on either copy after its kill (the death latch, to the end of the logs)
#   C5  one simulator: tools\own_overlap.py finds 0 keys owned on both copies at once
#   L   S-link PASS, with S-combat-own's reload exception (tools\link_l6_reload.py) when only L6 fails
# Judge self-test (synthetic logs): all four cases pass; without the remote death line of GG, K1 fails; with an
# "alive again" line, K2 fails.
#   tools\scenarios\S-kills-own.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
# The 3C keys this scenario's runs had at their old default 0 are pinned in -Set (2026-11-29, when OwnCombat, OwnConflict,
# ReplicaAliasKeep, ReplicaHold and OwnRebody went to default 1), so a rerun has the recorded runs' configuration.
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 9,
  [switch]$AsShipped,          # added 2026-12-06 (infrastructure, oracle unchanged): no pinned keys, the shipped defaults
  [string[]]$Extra = @(),       # added 2026-12-06 (infrastructure, oracle unchanged): more ini keys, e.g. Coop.ReplicaDie=2
  [string]$Out = $(Join-Path $env:TEMP 'skillsown'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'kills_own_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $(if ($AsShipped) { [string[]](@('Pilot.KeepFocus=1') + $Extra) } else { Add-OldDefaults ([string[]](@('Coop.Avatar=2', 'Coop.Guards=2', 'Coop.GuardKeyBind=1', 'Coop.ReplicaSpawn=1', 'Coop.OwnCombat=1', 'Coop.OwnConflict=1', 'Coop.ReplicaAliasKeep=1', 'Coop.ReplicaHold=0', 'Coop.OwnRebody=0', 'Pilot.KeepFocus=1') + $Extra)) })
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-kills-own FAIL (no S-link roles)'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$k = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase K at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
if (-not $k.Success) { 'S-kills-own INVALID (the rig did not reach the kill phase)'; return }
$j = @(& py -3.14 (Join-Path $tools 'kills_own_judge.py') $lh $lj $k.Groups[2].Value $k.Groups[1].Value)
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
foreach ($n in 'V', 'K1', 'K2') { $r[$n] = Flag $n }
$r.C5 = $ovRc -eq 0
"S-kills-own L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L) { 'FAIL' } elseif (-not $r.V) { 'INVALID (a case had no kill with a body on both copies)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-kills-own " + $verdict

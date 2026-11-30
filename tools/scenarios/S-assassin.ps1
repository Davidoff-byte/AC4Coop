# S-assassin (docs/v2/design/coop-model.md 3E "assassination pairs"): a measurement, pre-registered 2026-11-30 before its
# first run. The guest assassinates a calm soldier next to it (assassin_rig.ps1); tools\assassin_judge.py measures, on
# the host (the watcher), whether its body of the victim plays the victim's paired animation (M-a), when it dies (M-b) and
# whether the guest's body there plays the assassin animation at the kill (M-c). Two cases:
#   -Near 1 (default, shipped OwnNear=1): the near rule hands the soldier to the guest before the kill, so the guest
#           kills its own guard natively and the host shows a replica
#   -Near 0: the soldier stays the host's; the guest's assassination lands on a replica (a damage request to the host)
# No verdict: the numbers decide whether 3E needs code for the pair. L (S-link PASS, reload exception for L6) is reported.
#   tools\scenarios\S-assassin.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> [-Near 0]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [ValidateSet(0, 1)][int]$Near = 1,
  [int]$Minutes = 7,
  [string]$Out = $(Join-Path $env:TEMP 'sassassin'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'assassin_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.Avatar=2', 'Coop.Guards=2', 'Coop.GuardKeyBind=1', 'Coop.ReplicaSpawn=1', 'Coop.OwnCombat=1', 'Coop.OwnConflict=1',
         'Coop.ReplicaAliasKeep=1', 'Coop.ReplicaHold=1', 'Coop.OwnRebody=1', "Coop.OwnNear=$Near", 'Coop.ReplicaBlind=1', 'Log.Detect=1', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-assassin: no S-link roles'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$s = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase S at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
$e = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase E at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
if (-not $s.Success -or -not $e.Success) { 'S-assassin INVALID (the rig did not reach phases S and E)'; return }
& py -3.14 (Join-Path $tools 'assassin_judge.py') $lh $lj $s.Groups[2].Value $e.Groups[2].Value $s.Groups[1].Value $e.Groups[1].Value
"S-assassin near=$Near L: $([bool]($link | Select-String '^S-link PASS'))"

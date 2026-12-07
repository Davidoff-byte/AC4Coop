# S-assassin (docs/v2/design/coop-model.md 3E "assassination pairs"): a measurement, pre-registered 2026-11-30 before its
# first run. The guest assassinates a calm soldier next to it (assassin_rig.ps1); tools\assassin_judge.py measures, on
# the host (the watcher), whether its body of the victim plays the victim's paired animation (M-a), when it dies (M-b) and
# whether the guest's body there plays the assassin animation at the kill (M-c). Two cases:
#   -Near 1 (default, shipped OwnNear=1): the near rule hands the soldier to the guest before the kill, so the guest
#           kills its own guard natively and the host shows a replica
#   -Near 0: the soldier stays the host's; the guest's assassination lands on a replica (a damage request to the host)
# No verdict: the numbers decide whether 3E needs code for the pair. L (S-link PASS, reload exception for L6) is reported.
# Amended 2026-12-01 (pre-registered in docs/v2/evidence/combat3e-2026-12-01.md before its first run; runs 1-3 stand as
# judged): the rig starts the assassination with the pilot's assassinate command (assassin_rig.ps1 v3; pad X never did),
# -Pair 0|1 sets [Coop] AssassinPair (0 = the control), Log.HitFx=1 adds the FX lines, and the verdict is
# tools\assassin_judge.py's VERDICT2 (A, V, N >= 2, Ma >= 0.8 N, -0.5 <= Mb <= 1.5 s, Mc) with L:
#   PASS = L and VERDICT2 PASS; INVALID when A or V is false (no assassination started, or no kill).
#   tools\scenarios\S-assassin.ps1 -Asi bin\v2\combat3e\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Pair 1 [-Near 0]
#   tools\scenarios\S-assassin.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> [-Near 0]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [ValidateSet(0, 1)][int]$Near = 1,
  [ValidateSet(0, 1)][int]$Pair = 0,
  [string[]]$Extra = @(),   # added 2026-12-07 (infrastructure, oracle unchanged): more ini keys, e.g. Coop.SightOwnerRecheck=1
  [int]$Minutes = 7,
  [string]$Out = $(Join-Path $env:TEMP 'sassassin'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
# Shared rig (2026-12-01, combat3e): start nothing while another run holds it; the rig acts only on copies whose rig.lock
# names this run's ASI (another session's S-boot once took the rig between a check and this script's start)
if (@(Get-Process AC4BFSP -ErrorAction SilentlyContinue).Count -or (Test-Path 'D:\AC4-RE\rig.lock')) { 'S-assassin NOT RUN (the rig is busy)'; return }
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'assassin_rig.ps1')`"", '-Repo', "`"$repo`"", '-Owner', "`"$Asi`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.Avatar=2', 'Coop.Guards=2', 'Coop.GuardKeyBind=1', 'Coop.ReplicaSpawn=1', 'Coop.OwnCombat=1', 'Coop.OwnConflict=1',
         'Coop.ReplicaAliasKeep=1', 'Coop.ReplicaHold=1', 'Coop.OwnRebody=1', "Coop.OwnNear=$Near", 'Coop.ReplicaBlind=1', "Coop.AssassinPair=$Pair", 'Log.Detect=1', 'Log.HitFx=1', 'Pilot.KeepFocus=1') + $Extra
# if S-link cannot start (the shared rig taken by another session's run), stop the rig at once (rewrite/v2 ee45acf)
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-assassin: no S-link roles'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$s = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase S at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
$e = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase E at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
if (-not $s.Success -or -not $e.Success) { 'S-assassin INVALID (the rig did not reach phases S and E)'; return }
$j = @(& py -3.14 (Join-Path $tools 'assassin_judge.py') $lh $lj $s.Groups[2].Value $e.Groups[2].Value $s.Groups[1].Value $e.Groups[1].Value); $j
$L = [bool]($link | Select-String '^S-link PASS')
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$v2 = "$($j | Where-Object { $_ -like 'VERDICT2*' } | Select-Object -Last 1)"
"S-assassin near=$Near pair=$Pair L: $L | $v2"
$verdict = if (-not $L) { 'FAIL' } elseif ($v2 -notmatch 'A=True' -or $v2 -notmatch 'V=True') { 'INVALID (no assassination or no kill)' } elseif ($v2 -match 'PASS=True') { 'PASS' } else { 'FAIL' }
"S-assassin near=$Near pair=$Pair " + $verdict

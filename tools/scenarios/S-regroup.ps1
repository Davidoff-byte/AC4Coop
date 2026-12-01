# S-regroup ([Coop] RegroupKey: on foot, a key press takes you to the partner's side). Pre-registered 2026-12-01, before its
# first run. S-link from the Havana boot save, 7 min, with Coop.RegroupKey=117 (F6), beside regroup_rig.ps1: six times
# the host teleports 35-60 m along the streets and the guest's window gets a real F6 press; then the guest is put 35-60 m
# off and the host's window gets F6. Judged with tools\regroup_judge.py (both whole logs):
#   G1  the guest moved on >= 5 of 6 presses, the host on its 1 press
#   G2  every judged move: R1 the spot within 3.0 m of the partner's own position, R2 the write read back within 0.5 m,
#       R3 3-9 s later still there (ctx 4, within 2.0 m planar, 1.0 m in z: not fallen, not pushed off)
#   G3  each copy counted exactly the presses sent to its own window (the key acts only with focus)
#   C   0 crash contexts;  L  S-link PASS with the L6 reload exception
#   Reported: refusal reasons, the spot used (0 behind, 1-2 beside, 3 the partner's own).
#   Run 1 (5bd00d9 build 5859DFD2): FAIL (G1-G3): 0 of 7 real F6 presses seen on either copy (`[Stats] regroup press=0`):
#   a hidden background rig cannot give a game window the foreground, which the key check requires. L, C PASS.
#   Amendment 1 (before run 2; bars unchanged): each press is the DevTools pilot's regroup command (`pilot.py regroup`:
#   sync/regroup TestPress, the key's own action at the next tick); G3 counts those. The key path itself (foreground +
#   GetAsyncKeyState) is UNVERIFIED: the owner's manual test.
#   tools\scenarios\S-regroup.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 7,
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = Join-Path $env:TEMP 'sregroup_rig.log'
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'regroup_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set @('Coop.RegroupKey=117', 'Pilot.KeepFocus=1')
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-regroup FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$sg = @($rigOut | Where-Object { $_ -match '^press \d+ guest' }).Count
$sh = @($rigOut | Where-Object { $_ -match '^press \d+ host' }).Count
$j = @(& py -3.14 (Join-Path $tools 'regroup_judge.py') $lh $lj $sg $sh); $j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'G1', 'G2', 'G3') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-regroup L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash; presses sent guest $sg host $sh)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif ($sg -lt 5 -or $sh -lt 1) { 'INVALID (the rig sent too few presses)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-regroup " + $verdict

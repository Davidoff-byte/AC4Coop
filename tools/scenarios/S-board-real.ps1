# S-board-real ([Coop] Boarding: a boarding started by a player at the prompt crosses copies). Pre-registered 2026-12-06,
# before its first run. S-board (run 3 PASS) is plumbing: the guest posts the boarding sub-chart's own events. Here the
# host's player presses at a crippled ship. S-link from the Havana boot save with Coop.PeerShip=1, Coop.Naval=1,
# Coop.Boarding=1, Coop.ShipReplaySettleMs=15000, Dev.NavalTestHitSec=10, Dev.NavalTestHitPct=100 and Dev.BoardTestSec=9999
# (the guest's test hits only boardable classes and skip crippled ships; its own fake boarding never fires), beside
# board_real_rig.ps1: both to sea, wait for a crippled host ship, the host's Jackdaw teleported beside it, presses
# B 0.2 s, B 1.5 s, X, Y (8 s each, until the ship reads Boarded), then 120 s observed.
# Judged with tools\board_real_judge.py: R0 (precondition), R1 real start, R2 crossed within 2 s, R3 the guest's copy
# holds; C 0 crash contexts; L S-link PASS with the L6 reload exception.
# Verdict: PASS iff R0-R3, C, L; INVALID if R0 fails; FAIL otherwise (R1 alone failing = no press started a boarding:
# the input, not the sync). Not judged: the battle and its outcome (no one fights), frames in %TEMP%\sboardreal_frames.
#   tools\scenarios\S-board-real.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
# Run 1 (play75 asi f00b221e): FAIL on R1 only (R0 True: crippled 00800008; L, C True). No press started a boarding: one
# teleport 22 m beside a 17 s old position, the B taps landed while the Jackdaw sailed (B at the wheel is "stop"), the
# board hint stayed greyed. Amendment 1 (after run 1, before run 2; rig infrastructure, checks unchanged): up to 6
# approaches 12 m beside the newest track position, stopped first.
# Run 2 (play75 asi f00b221e): PASS. R0 crippled 0080000D; R1 approach 1's B press boarded it on the host (state 08 ->
# 18, frame: "ship boarding: kill enemy crew 0/5"); R2 the guest's copy entered boarding phase 1 0.01 s later (5.4 ms);
# R3 held (no sink on either copy); L (L6 reload exception), C 0 crash contexts.
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 16,
  [string]$Out = $(Join-Path $env:TEMP 'sboardreal'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'board_real_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Naval=1', 'Coop.Boarding=1', 'Dev.NavalTestHitSec=10', 'Dev.NavalTestHitPct=100', 'Dev.BoardTestSec=9999', 'Pilot.KeepFocus=1')
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set }
catch { if (-not $rig.HasExited) { $rig | Stop-Process -Force }; "$('S-board-real') INVALID (S-link threw: $_)"; return }   # never leave the rig waiting
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-board-real FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[Board\] (on|host ship)' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
function PhaseLines($name) { [regex]::Match("$($rigOut | Where-Object { $_ -like "phase $name at*" })", 'guestLogLine (\d+) hostLogLine (\d+)') }
$k = PhaseLines 'P'; $f = PhaseLines 'F'
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
if (-not $k.Success -or -not $f.Success) {
  "S-board-real L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-board-real FAIL (crash context)' } else { 'S-board-real INVALID (the rig did not reach phases P and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'board_real_judge.py') $rigLog $lh $lj $k.Groups[2].Value $f.Groups[2].Value $k.Groups[1].Value $f.Groups[1].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'R0', 'R1', 'R2', 'R3') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-board-real L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.R0) { 'INVALID (no crippled host ship)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-board-real " + $verdict

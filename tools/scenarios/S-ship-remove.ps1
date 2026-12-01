# S-ship-remove (crash 0x00539D6E, 4b-2 run 5 and S-board run 2: both on the guest after we removed a replay hull; the
# faulting NPC behaviour uses a prop component cached by sub_13EE710 and never refreshed). Hypothesis: World::RemoveEntity
# takes our replay hull and leaves its crew; the engine's own unspawn (the spawning request's release) takes both.
# Pre-registered 2026-12-01, before its first run. Two arms, one run each: -Arm 0 (World::RemoveEntity, today) and -Arm 1
# ([Coop] ShipRemoveByRequest=1). S-link from the Havana boot save with the S-naval config (100 % test hits sink the
# guest's targets, so the host's ships leave and the guest removes its replay hulls), beside sea_aboard_rig.ps1 -Pvp with
# 420 s of S. Judged with tools\remove_judge.py on the guest log (the removal probe: bodies within 30 m of a removed hull
# before, and 3 s after):
#   H0 (arm 0)  the bodies stay: median after/before >= 0.5 over >= 2 removals with >= 3 bodies before
#   H1 (arm 1)  the bodies go: median after/before <= 0.2 over >= 2 such removals, >= 1 through the request
#   C  0 crash contexts;  L  S-link PASS with the L6 reload exception;  V  at sea
# Decision: H0 and H1 both PASS = the hypothesis holds for the crew; ShipRemoveByRequest then goes into the next defaults
# soak. Either failing = the hypothesis is wrong or unproven: no default change.
#   tools\scenarios\S-ship-remove.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 0|1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 17,
  [string]$Out = $(Join-Path $env:TEMP 'sshipremove'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '420', '-Pvp') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Naval=1', 'Dev.NavalTestHitSec=15', 'Dev.NavalTestHitPct=100', 'Dev.NavalAiHitSec=20',
         "Coop.ShipRemoveByRequest=$Arm", 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-ship-remove FAIL (no S-link roles)'; return }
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
$r.V = ("$rigOut" -match 'at sea host: yes') -and ("$rigOut" -match 'at sea guest: yes')
$j = @(& py -3.14 (Join-Path $tools 'remove_judge.py') $lj $Arm)
$j
$jl = "$($j | Select-Object -Last 1)"
$h = if ($Arm -eq 0) { 'H0' } else { 'H1' }
$r[$h] = [regex]::Match($jl, "\b$h=(\w+)").Groups[1].Value -eq 'True'
"S-ship-remove arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-ship-remove arm $Arm " + $verdict

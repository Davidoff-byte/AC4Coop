# S-ghostflag (an experiment, DevTools Dev.GhostPlayerFlagAfterSec: the ghost's GcLShip player-ship byte +0x398 set; does the
# AI then spare the ghost as it spares the player? S-faction run 1: our ship and the ghost resolve to the same faction and get
# the same EnemyOf, so faction is not it). Pre-registered 2026-12-01, before its first run. S-link with Coop.PeerShip=1, Coop.ShipReplaySettleMs=15000,
# Coop.Naval=1 (its detour counts the AI hits on a ghost), Dev.GhostPlayerFlagAfterSec=300 (the flag waits 5 min after
# the ghost appears: the first part of S is the control), Dev.FactionProbeSec=60, from the Havana boot
# save, beside sea_aboard_rig.ps1 -Pvp -Follow -SoakSec 600 (both to sea, S 600 s, the ships kept together, no fire of
# our own). Judged with tools\ghostflag_judge.py over the host's S:
#   V    both copies at sea
#   GF1  the flag was set on the host inside S
#   GF2  the host's AI hits on the ghost per minute after the flag <= 20 % of before (judged when before >= 1/min, else NA)
#   C    0 crash contexts written in the run;  L  S-link PASS with the L6 reload exception
#   Run 1 (f87eb73 build A6404EA1): FAIL on GF2 (GF1, L, C, V PASS): AI hits on the ghost 17.0/min before the byte, 14.5/min
#   after: the AI does not spare the player's ship by its player-ship byte. Next: S-ghostneutral (EnemyOf for ghosts).
#   tools\scenarios\S-ghostflag.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 22,
  [string]$Out = $(Join-Path $env:TEMP 'sghostflag'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '600', '-Pvp', '-Follow') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Naval=1', 'Dev.GhostPlayerFlagAfterSec=300', 'Dev.FactionProbeSec=60', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-ghostflag FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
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
$r.V = ("$rigOut" -match 'at sea host: yes') -and ("$rigOut" -match 'at sea guest: yes')
if (-not $s.Success -or -not $f.Success) {
  "S-ghostflag L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-ghostflag FAIL (crash context)' } else { 'S-ghostflag INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'ghostflag_judge.py') $lh $s.Groups[2].Value $f.Groups[2].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
$r['GF1'] = [regex]::Match($jl, '\bGF1=(\w+)').Groups[1].Value -eq 'True'
$fa3 = [regex]::Match($jl, '\bGF2=(\w+)').Groups[1].Value
if ($fa3 -ne 'NA') { $r['GF2'] = $fa3 -eq 'True' }
"S-ghostflag L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash; GF2 $fa3)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-ghostflag " + $verdict

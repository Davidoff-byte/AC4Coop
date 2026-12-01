# S-ghoststealth (an experiment, DevTools Dev.GhostStealthAfterSec: the mission action ActionSetShipDetection's sequence on the
# partner's ghost: its GcLShip +0x54C (the debug menu's "Naval Invisible", sub_13CB520: On when 0) set 0 and a NavalOrderEvent
# type 40 posted to it (the GcLShip order handler sub_122DF00 case 40, a non-player ship's detection counter). Do this copy's AI
# ships then stop firing at the ghost? S-ghostneutral run 3: the game never asked EnemyOf about the ghost (all 56 answers were
# our own probe's) and no targeted fire order went to it, so neither is the AI's path.) Pre-registered 2026-12-01, before its
# first run. S-link with Coop.PeerShip=1, Coop.ShipReplaySettleMs=15000, Coop.Naval=1 (its detour counts the AI hits on a
# ghost), Dev.GhostStealthAfterSec=300 (5 min after the ghost appears: the first part of S is the control), Dev.TargetProbe=6
# (reported only: up to 6 AI attackers of the ghost and a control ship scanned for references to the ghost), from the Havana
# boot save, beside sea_aboard_rig.ps1 -Pvp -Follow -SoakSec 600 (both to sea, S 600 s, the ships kept together, no fire of
# our own). Judged with tools\ghostflag_judge.py over the host's S (its switch line: "stealth on: ok 1"):
#   V    both copies at sea
#   GF1  the sequence ran on the host inside S (ok 1)
#   GF2  the host's AI hits on the ghost per minute after it <= 20 % of before (judged when before >= 1/min, else NA)
#   C    0 crash contexts written in the run;  L  S-link PASS with the L6 reload exception
#   Run 1 (4b3c7c8 build 225C977D): FAIL on GF1, not informative for the stealth arm: the host's ghost was rebuilt at ~450 s
#   and the stealth timer counted from the rebuild (S-ghostneutral run 1's bug again), so only the guest applied it (501 s).
#   The probe (reported) found the answer instead: 5 of 5 probed attackers held the ghost's handle at GcLShip +0x544 /
#   +0x8D8 / +0x8DC (+0x108 / +0x8E0), the AI target picker's fields; the 267 s control held none. Retired: GhostNeutral now
#   refuses the ghost in that picker's filter (S-ghostneutral amendment 2); Dev.GhostStealthAfterSec is removed.
#   tools\scenarios\S-ghoststealth.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 22,
  [string]$Out = $(Join-Path $env:TEMP 'sghoststealth'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '600', '-Pvp', '-Follow') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Naval=1', 'Dev.GhostStealthAfterSec=300', 'Dev.TargetProbe=6', 'Pilot.KeepFocus=1')
# the rig waits for any two copies in the world: if S-link cannot start (the shared rig taken by another session's run),
# stop it at once, or it would drive that run's copies (2026-12-01, S-ghoststealth run 1's first try)
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-ghoststealth FAIL (no S-link roles)'; return }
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
  "S-ghoststealth L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-ghoststealth FAIL (crash context)' } else { 'S-ghoststealth INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'ghostflag_judge.py') $lh $s.Groups[2].Value $f.Groups[2].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
$r['GF1'] = [regex]::Match($jl, '\bGF1=(\w+)').Groups[1].Value -eq 'True'
$fa3 = [regex]::Match($jl, '\bGF2=(\w+)').Groups[1].Value
if ($fa3 -ne 'NA') { $r['GF2'] = $fa3 -eq 'True' }
"S-ghoststealth L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash; GF2 $fa3)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-ghoststealth " + $verdict

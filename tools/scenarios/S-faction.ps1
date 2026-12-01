# S-faction ([Coop] GhostFaction: a partner's ghost takes our own ship's faction, so the AI ships judge it as they judge
# the player). Pre-registered 2026-12-01, before its first run. S-link with Coop.PeerShip=1, Coop.ShipReplaySettleMs=15000,
# Coop.Naval=1 (its detour counts the AI hits on a ghost), Coop.GhostFaction=1, Dev.GhostFactionAfterSec=300 (the copy
# waits 5 min after the ghost appears: the first part of S is the control), Dev.FactionProbeSec=20, from the Havana boot
# save, beside sea_aboard_rig.ps1 -Pvp -Follow -SoakSec 600 (both to sea, S 600 s, the ships kept together, no fire of
# our own). Judged with tools\faction_judge.py over S:
#   V    both copies at sea
#   FA1  the copy wrote a path on both copies and the ghost's faction then equals our own ship's
#   FA2  after the copy, enemyOf(ai, ghost) == enemyOf(ai, own) on >= 90 % of >= 10 AI-ship rows (within 600 m)
#   FA3  the host's AI hits on the ghost per minute after the copy <= 20 % of before (judged when before >= 1/min)
#   C    0 crash contexts written in the run;  L  S-link PASS with the L6 reload exception
#   Run 1 (a1da8ae build 0B339AF8): FAIL (FA1, FA2; L), and the hypothesis is refuted: our ship and the ghost resolve to the
#   same faction (FFADF4C0, vt 027043E0 Faction; path ?: neither ai+0xA4 nor the logic cells), so the copy had nothing to
#   do (path -), and EnemyOf(ai, own) == EnemyOf(ai, ghost) on 90 of 95 AI rows (83 hostile to both). The AI spares the
#   player's ship by something else (next: S-ghostflag, the player-ship byte).
#   tools\scenarios\S-faction.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 22,
  [string]$Out = $(Join-Path $env:TEMP 'sfaction'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '600', '-Pvp', '-Follow') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Naval=1', 'Coop.GhostFaction=1', 'Dev.GhostFactionAfterSec=300', 'Dev.FactionProbeSec=20', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-faction FAIL (no S-link roles)'; return }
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
  "S-faction L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-faction FAIL (crash context)' } else { 'S-faction INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'faction_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'FA1', 'FA2') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$fa3 = [regex]::Match($jl, '\bFA3=(\w+)').Groups[1].Value
if ($fa3 -ne 'NA') { $r['FA3'] = $fa3 -eq 'True' }
"S-faction L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash; FA3 $fa3)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-faction " + $verdict

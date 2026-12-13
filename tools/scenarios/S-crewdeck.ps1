# S-crewdeck: do crew stay on their ship's deck on the other copy? ([Coop] CrewDeck; docs/v2/design/parity.md K1 / K2)
# Pre-registered 2026-12-10, before its first run. The owner: "no falling out ship crew".
# docs/v2/re/ship-crew.md: a replica crew member was placed in world space at host now - GuardDelayMs (150 ms) on a hull
# drawn at - AiShipDelayMs (400 ms) / PeerShipDelayMs (250 ms), mostly with physics=0. CrewDeck=1 streams the pose in
# the ship's frame and places it on this copy's hull as drawn now, with physics.
# Run: S-link (-Minutes 16) from the Havana boot save, every default, plus Coop.CrewDeck=<Arm>, Coop.RemoveOnce=1,
# Log.Deck=1, beside sea_aboard_rig.ps1 -SoakSec 600 -EWaitSec 30 -Follow (both Jackdaws sail near each other for 10 min,
# then the rig's three fast travels). DevTools ASI. Checks (tools\deck_judge.py over both logs, whole run):
#   N  >= 30 delay-matched owner / replica pairs of a body standing on a ship (else INVALID)
#   K1 the replica stands on the same ship as its owner on >= 99.5 % of pairs
#   K2 |replica ship-local - owner ship-local| p95 <= 0.5 m
#   C  0 crash contexts written during the run
# Arm 1 PASS iff N, K1, K2, C. Arm 0 is the control: expected FAIL on K1 or K2 (if arm 0 passes too, this rig does not
# reproduce the owner's report and the fix is unshown either way: INVALID as evidence).
#   tools\scenarios\S-crewdeck.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 30,
  [string[]]$Extra = @(),
  [string]$Out = $(Join-Path $env:TEMP 'screwdeck'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '600', '-EWaitSec', '30', '-Follow', '-RegroupFar') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @("Coop.CrewDeck=$Arm", 'Coop.RemoveOnce=1', 'Log.Deck=1', 'Pilot.KeepFocus=1') + $Extra
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut | Select-Object -Last 8
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-crewdeck FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart)
$keep = Join-Path $repo "local\crewdeck-arm$Arm-$(Get-Date -Format yyyyMMdd-HHmmss)"
New-Item -ItemType Directory -Force $keep | Out-Null
Copy-Item $lh, $lj $keep -ErrorAction SilentlyContinue; $crash | Copy-Item -Destination $keep -ErrorAction SilentlyContinue
$cfg = @($lh, $lj | ForEach-Object { Select-String -Path $_ -Pattern '\[Config\] . \[Coop\] CrewDeck=(\d+)' | Select-Object -First 1 | ForEach-Object { $_.Matches[0].Groups[1].Value } })
"CrewDeck read: $($cfg -join ', ') (want $Arm)"
$j = @(& py -3.14 (Join-Path $tools 'deck_judge.py') $lh $lj); $j
$jl = "$($j | Select-Object -Last 1)"
$v = [regex]::Match($jl, 'VERDICT=(\w+)').Groups[1].Value
$c = $crash.Count -eq 0
"S-crewdeck arm $Arm L: judge=$v C=$c (crash contexts $($crash.Count); logs kept in $keep)"
if (@($cfg | Where-Object { $_ -eq "$Arm" }).Count -ne 2) { "S-crewdeck arm $Arm INVALID (CrewDeck not read as $Arm on both copies)"; return }
if ($v -eq 'INVALID') { "S-crewdeck arm $Arm INVALID (too few crew pairs)"; return }
# amendment 2026-12-10 before arm 1 ran (journal lesson 144): arm 1 needs the fix's own path: plans > 0 on some copy
$plans = @($lh, $lj | ForEach-Object { Select-String -Path $_ -Pattern '\[Stats\] crewdeck tx=(\d+) plans=(\d+)' | Select-Object -Last 1 | ForEach-Object { [int64]$_.Matches[0].Groups[2].Value } } | Measure-Object -Sum).Sum
"crewdeck plans (both copies): $plans"
if ($Arm -eq 1 -and -not $plans) { "S-crewdeck arm 1 INVALID (CrewDeck placed no replica: plans=0)"; return }
if ($Arm -eq 1) { "S-crewdeck arm 1 " + $(if ($v -eq 'PASS' -and $c) { 'PASS' } else { 'FAIL' }) }
else { "S-crewdeck arm 0 " + $(if ($v -eq 'FAIL') { 'CONTROL OK' } else { 'CONTROL BAD (the drift did not reproduce)' }) }

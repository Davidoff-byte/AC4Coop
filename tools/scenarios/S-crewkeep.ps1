# S-crewkeep: does a player's Jackdaw crew stay one crew per copy at sea? ([Coop] CrewKeep)
# Pre-registered 2026-12-12, before its first run. Live with the owner 2026-12-12 (session 6, guest log): after a fast
# travel the host's crew bodies were freed, their NetIds went to the guest ('claim while not loaded here'), and the guest
# ended with owner=49 bodies near its ship (its own crew is ~23): 7 Adewales and stacked crew on its deck.
# Run: the S-crewdeck rig (S-link from the Havana boot save, every default, CrewDeck=1, RemoveOnce=1, beside
# sea_aboard_rig.ps1 -SoakSec 600 -EWaitSec 30 -Follow -RegroupFar: 10 min of sailing together, then three fast travels),
# plus Coop.CrewKeep=<Arm>. DevTools ASI. Checks (both logs, whole run):
#   T  0 '[Own] transfer' lines whose NetId streamed a Jackdaw deck pose on its owner (see tools/crewkeep_judge.py)
#   O  max '[Stats] owned ... owner=' on each copy <= 32 after the copies reach sea (one crew plus a few guards)
#   C  0 crash contexts written during the run
# Arm 1 PASS iff T, O, C and '[Stats] crewkeep' was logged. Arm 0 is the control: expected FAIL on T or O (if arm 0 passes
# too, this rig does not reproduce the report: INVALID as evidence).
#   tools\scenarios\S-crewkeep.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 16,
  [string]$Out = $(Join-Path $env:TEMP 'screwkeep'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '600', '-EWaitSec', '30', '-Follow', '-RegroupFar') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.CrewDeck=1', "Coop.CrewKeep=$Arm", 'Coop.RemoveOnce=1', 'Log.Deck=1', 'Pilot.KeepFocus=1')
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
@(Get-Content $rigLog -ErrorAction SilentlyContinue) | Select-Object -Last 8
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-crewkeep FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart)
$keep = Join-Path $repo "local\crewkeep-arm$Arm-$(Get-Date -Format yyyyMMdd-HHmmss)"
New-Item -ItemType Directory -Force $keep | Out-Null
Copy-Item $lh, $lj $keep -ErrorAction SilentlyContinue; $crash | Copy-Item -Destination $keep -ErrorAction SilentlyContinue
$cfg = @($lh, $lj | ForEach-Object { Select-String -Path $_ -Pattern '\[Config\] . \[Coop\] CrewKeep=(\d+)' | Select-Object -First 1 | ForEach-Object { $_.Matches[0].Groups[1].Value } })
"CrewKeep read: $($cfg -join ', ') (want $Arm)"
if (@($cfg | Where-Object { $_ -eq "$Arm" }).Count -ne 2) { "S-crewkeep arm $Arm INVALID (CrewKeep not read as $Arm on both copies)"; return }
$j = @(& py -3.14 (Join-Path $tools 'crewkeep_judge.py') $lh $lj); $j
$jl = "$($j | Select-Object -Last 1)"
$v = [regex]::Match($jl, 'VERDICT=(\w+)').Groups[1].Value
$c = $crash.Count -eq 0
"S-crewkeep arm $Arm L: judge=$v C=$c (crash contexts $($crash.Count); logs kept in $keep)"
if ($v -eq 'INVALID') { "S-crewkeep arm $Arm INVALID (no sea phase in the logs)"; return }
$ran = @($lh, $lj | ForEach-Object { Select-String -Path $_ -Pattern '\[Stats\] crewkeep ' -Quiet }) -contains $true
if ($Arm -eq 1 -and -not $ran) { 'S-crewkeep arm 1 INVALID (no [Stats] crewkeep line: the fix did not run)'; return }
if ($Arm -eq 1) { "S-crewkeep arm 1 " + $(if ($v -eq 'PASS' -and $c) { 'PASS' } else { 'FAIL' }) }
else { "S-crewkeep arm 0 " + $(if ($v -eq 'FAIL') { 'CONTROL OK' } else { 'CONTROL BAD (the handover did not reproduce)' }) }

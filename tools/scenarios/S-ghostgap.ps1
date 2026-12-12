# S-ghostgap: is the partner's ship on each copy within 30 s of every fast travel? ([Coop] PeerShipHold)
# Pre-registered 2026-12-12, before its first run. S-crewkeep arm 1 c (DevTools 4392b80, logs local/crewkeep-arm1-20261212-
# 220213): after each travel every ghost built was destroyed 0.1-0.5 s later for 76-197 s (strong handle count to 0, no
# removal queued); krys saw only the map icon for ~2.5 min. Control: tools/ghostgap_judge.py on those logs = FAIL (gaps
# 86 / 197 s host, 76 / 33 / 149 s guest).
# Run: the S-crewkeep rig (S-link from the Havana boot save, CrewDeck=1, CrewKeep=1, RemoveOnce=1, sea_aboard_rig.ps1
# -SoakSec 600 -EWaitSec 30 -Follow -RegroupFar: sailing together, then three fast travels) plus Coop.PeerShipHold=<Arm>.
# DevTools ASI. Checks (both logs, whole run):
#   G  tools/ghostgap_judge.py: every world entry's gap to a ghost that lives >= 10 s is <= 30 s, on both copies
#   C  0 crash contexts written during the run
# Arm 1 PASS iff G, C and the stats line shows 'hold' > 0. Arm 0 is the control (the arm 1 c logs above serve as one).
#   tools\scenarios\S-ghostgap.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 16,
  [string]$Out = $(Join-Path $env:TEMP 'sghostgap'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '600', '-EWaitSec', '30', '-Follow', '-RegroupFar') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.CrewDeck=1', 'Coop.CrewKeep=1', "Coop.PeerShipHold=$Arm", 'Coop.RemoveOnce=1', 'Log.Deck=1', 'Pilot.KeepFocus=1')
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
@(Get-Content $rigLog -ErrorAction SilentlyContinue) | Select-Object -Last 8
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-ghostgap FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart)
$keep = Join-Path $repo "local\ghostgap-arm$Arm-$(Get-Date -Format yyyyMMdd-HHmmss)"
New-Item -ItemType Directory -Force $keep | Out-Null
Copy-Item $lh, $lj $keep -ErrorAction SilentlyContinue; $crash | Copy-Item -Destination $keep -ErrorAction SilentlyContinue
$cfg = @($lh, $lj | ForEach-Object { Select-String -Path $_ -Pattern '\[Config\] . \[Coop\] PeerShipHold=(\d+)' | Select-Object -First 1 | ForEach-Object { $_.Matches[0].Groups[1].Value } })
"PeerShipHold read: $($cfg -join ', ') (want $Arm)"
if (@($cfg | Where-Object { $_ -eq "$Arm" }).Count -ne 2) { "S-ghostgap arm $Arm INVALID (PeerShipHold not read as $Arm on both copies)"; return }
$j = @(& py -3.14 (Join-Path $tools 'ghostgap_judge.py') $lh $lj); $j
$jl = "$($j | Select-Object -Last 1)"
$v = [regex]::Match($jl, 'VERDICT=(\w+)').Groups[1].Value
$c = $crash.Count -eq 0
"S-ghostgap arm $Arm L: judge=$v C=$c (crash contexts $($crash.Count); logs kept in $keep)"
if ($v -eq 'INVALID') { "S-ghostgap arm $Arm INVALID (no ghost build in a log)"; return }
$hold = @($lh, $lj | ForEach-Object { Select-String -Path $_ -Pattern '\| hold (\d+) ' | Select-Object -Last 1 | ForEach-Object { [int]$_.Matches[0].Groups[1].Value } })
"holds: $($hold -join ', ')"
if ($Arm -eq 1 -and @($hold | Where-Object { $_ -gt 0 }).Count -eq 0) { 'S-ghostgap arm 1 INVALID (no hold taken: the fix did not run)'; return }
if ($Arm -eq 1) { "S-ghostgap arm 1 " + $(if ($v -eq 'PASS' -and $c) { 'PASS' } else { 'FAIL' }) }
else { "S-ghostgap arm 0 " + $(if ($v -eq 'FAIL') { 'CONTROL OK' } else { 'CONTROL BAD (the gap did not reproduce)' }) }

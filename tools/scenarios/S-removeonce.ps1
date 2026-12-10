# S-removeonce: does [Coop] RemoveOnce stop the double removal of the partner's ghost behind crash 0x009F9444?
# Pre-registered 2026-12-10, before its first run.
# The case (R6 attempt 3, host 11004): at the host's own fast travel at sea, the World sweep sub_562110 queued the removal
# of the guest's ghost (probe frame 00562182); peership kept it 5 s and removed it again (World::RemoveEntity); no
# destructor followed, and the next world unload (ft3) crashed in a statechart list walk, 0x009F9444.
# Run: S-link (-Minutes 14) from the Havana boot save, every default, plus Coop.RemoveOnce=<Arm>, beside
# sea_aboard_rig.ps1 -SoakSec 120 -EWaitSec 120 -Follow (both at sea; 2 min of sailing; ft1 guest, ft2 host, ft3 guest).
# DevTools ASI (the world-remove probe names the remover). Checks:
#   C  0 crash contexts written during the run
#   F  three fast travels confirmed, the traveller's world reloaded, both alive
#   X  >= 1 engine removal of a ghost (probe frames without 0070E88D) over both logs: the case was exercised
#   D  double removals (an engine removal, then our own removal of the ghost before the next build): arm 1: 0
#   R  each copy's last ghost event is a build (rebuilt after the forget)
# Arm 1 PASS iff C, F, X, D == 0, R. Arm 0 (control) CONTROL OK iff X and D >= 1 (the double removal reproduces; a crash
# is not required). An arm whose X is 0 is INVALID (the host's travel never caught a built ghost).
# Decision rule: arm 1 PASS and arm 0 CONTROL OK -> RemoveOnce defaults to 1 and R6 runs again with it.
#   tools\scenarios\S-removeonce.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 14,
  [string]$Out = $(Join-Path $env:TEMP 'sremoveonce'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '120', '-EWaitSec', '120', '-Follow') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @("Coop.RemoveOnce=$Arm", 'Pilot.KeepFocus=1')
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-removeonce FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart)
$keep = Join-Path $repo "local\removeonce-arm$Arm-$(Get-Date -Format yyyyMMdd-HHmmss)"
New-Item -ItemType Directory -Force $keep | Out-Null
Copy-Item $lh, $lj $keep -ErrorAction SilentlyContinue; $crash | Copy-Item -Destination $keep -ErrorAction SilentlyContinue
$cfg = @($lh, $lj | ForEach-Object { Select-String -Path $_ -Pattern '\[Config\] . \[Coop\] RemoveOnce=(\d+)' | Select-Object -First 1 | ForEach-Object { $_.Matches[0].Groups[1].Value } })
"RemoveOnce read: $($cfg -join ', ') (want $Arm)"
$r = [ordered]@{ C = ($crash.Count -eq 0) }
$ft = @($rigOut | Where-Object { $_ -match '^ft\d ' })
$r.F = ($ft.Count -eq 3) -and -not ($ft | Where-Object { $_ -notmatch 'confirmed True' -or $_ -notmatch 'both alive True' -or ([regex]::Match($_, 'reloads (\d+) -> (\d+)') | ForEach-Object { [int]$_.Groups[2].Value -le [int]$_.Groups[1].Value }) })
$j = @(& py -3.14 (Join-Path $tools 'removeonce_judge.py') $Arm $lh $lj); $j
$jl = "$($j | Select-Object -Last 1)"
$x = [int][regex]::Match($jl, '\bX=(\d+)').Groups[1].Value; $dd = [int][regex]::Match($jl, '\bD=(\d+)').Groups[1].Value
$r.X = $x -ge 1
$r.D = if ($Arm -eq 1) { $dd -eq 0 } else { $dd -ge 1 }
$r.R = [regex]::Match($jl, '\bR=(\w+)').Groups[1].Value -eq 'True'
$r.Cfg = @($cfg | Where-Object { $_ -eq "$Arm" }).Count -eq 2
"S-removeonce arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $($crash.Count); logs kept in $keep)"
if (-not $r.Cfg) { "S-removeonce arm $Arm INVALID (RemoveOnce not read as $Arm on both copies)"; return }
if (-not $r.X) { "S-removeonce arm $Arm INVALID (no engine removal of a ghost: the case was not exercised)"; return }
if ($Arm -eq 1) { "S-removeonce arm 1 " + $(if ($r.C -and $r.F -and $r.D -and $r.R) { 'PASS' } else { 'FAIL' }) }
else { "S-removeonce arm 0 " + $(if ($r.D) { 'CONTROL OK' } else { 'CONTROL BAD' }) }

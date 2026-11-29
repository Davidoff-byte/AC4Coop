# S-guards (docs/v2/design/phase3-combat.md 3a): the host's guards on the guest. Two copies on the Dry Tortuga fort dock
# (foot_rig.ps1: 58 pirates, role 17 = fighter), the host walked by the pilot. Runs S-link with Coop.Guards=1 (and the
# avatar stream, whose guest position centres the host's scan), then tools\guard_metrics.py. PASS iff S-link passes and:
#   G1 coverage: bound copies / host guards within 40 m of the guest >= 80 %
#   G2 reconstruction (interpolated target vs the host's guard 150 ms before) p95 <= 0.10 m
#   G3 alias kept (the copy still plays the host's action one own update later) >= 85 % (v1 lane: 89 % played)
#   G4 no crash (S-boot B5), the host scanned guards (host live > 0) and the guest bound some (binds > 0)
#   tools\scenarios\S-guards.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini [-Minutes 10]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [int]$Minutes = 10,
  [string]$Out = $(Join-Path $env:TEMP 'sguards'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'foot_rig.ps1')`"", '-Repo', "`"$repo`"", '-Out', "`"$Out`"", '-WalkSec', ([math]::Max(120, $Minutes * 60 - 280))) -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -Set (Add-OldDefaults 'Coop.Guards=1')
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 8
Get-Content $rigLog -ErrorAction SilentlyContinue | Select-Object -First 3
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-guards FAIL (no S-link roles)'; return }
$h = $m.Matches[0].Groups[1].Value; $j = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$h.txt"; $lj = Join-Path $GameDir "phase1_log_$j.txt"
$metrics = & py -3.14 (Join-Path $tools 'guard_metrics.py') $lh $lj
$metrics
function Num($pat) { $x = $metrics | Select-String $pat | Select-Object -First 1; if ($x) { [double]$x.Matches[0].Groups[1].Value } else { [double]::NaN } }
$cov = Num 'coverage .* = ([\d.]+) %'; $rec95 = Num '^rec: p50=[\d.]+ p95=([\d.]+)'; $kept = Num 'alias kept: .* = ([\d.]+) %'
$hostLive = @(Get-Content $lh | Select-String '\[Stats\] guards host live=([1-9]\d*)').Count
$binds = @(Get-Content $lj | Select-String '\[Stats\] guards guest .* binds=([1-9]\d*)').Count
$r = [ordered]@{ Link = [bool]($link | Select-String '^S-link PASS'); G1 = $cov -ge 80; G2 = $rec95 -le 0.10; G3 = $kept -ge 85; G4 = ($hostLive -gt 0 -and $binds -gt 0) }
"S-guards L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
"S-guards " + $(if ($r.Values -contains $false) { 'FAIL' } else { 'PASS' })

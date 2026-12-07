# S-freerun (2026-12-07, polish pass): parkour on the partner's screen. Two copies on the Havana boot save with the
# shipped ini (no old-default overrides), the host free-runs over Havana's streets and roofs (freerun_rig.ps1), the guest
# stands. Runs S-link (B1-B5, L1-L6), then tools\freerun_metrics.py on both logs. Judged on the host's puppet on the guest:
#   FR0 VALID iff the host spent >= 30 s climbing (its own ctx 30) and its z range >= 8 m; else INVALID (not judged)
#   FR1 alias kept >= 92 % in every on-foot context with >= 200 scored frames
#   FR2 reconstruction p95 <= 0.10 m, drive p95 <= 0.10 m, vertical drive p95 <= 0.10 m (feet at the owner's height)
#   FR3 snaps (a 100 ms step the puppet made that the owner did not, > 0.5 m) <= 1.0 per minute
#   FR4 S-link PASS (includes no crash context, no dump)
# Reported only: the guest's puppet on the host (it stands), per-context numbers, frames from the guest.
#   tools\scenarios\S-freerun.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini [-Minutes 9] [-Set k=v,...]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [int]$Minutes = 9,
  [string[]]$Set = @(),
  [string]$Out = $(Join-Path $env:TEMP 'sfreerun'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'freerun_rig.ps1')`"", '-Repo', "`"$repo`"", '-Out', "`"$Out`"", '-RunSec', ([math]::Max(120, $Minutes * 60 - 260))) -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -Set (@('Pilot.Enabled=1') + $Set)
if (-not $rig.WaitForExit(90000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
Get-Content $rigLog -ErrorAction SilentlyContinue
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-freerun FAIL (no S-link roles)'; return }
$h = $m.Matches[0].Groups[1].Value; $j = $m.Matches[0].Groups[2].Value
$la = Join-Path $GameDir "phase1_log_$h.txt"; $lb = Join-Path $GameDir "phase1_log_$j.txt"
Push-Location $tools
$metrics = & py -3.14 (Join-Path $tools 'freerun_metrics.py') $la $lb
Pop-Location
$metrics
$fr = $metrics | Select-String '^FR host->guest: ' | Select-Object -First 1
if (-not $fr) { 'S-freerun FAIL (no metrics)'; return }
function N($name) { $x = [regex]::Match($fr.Line, "$name=([-\d.na]+)"); if ($x.Success -and $x.Groups[1].Value -notmatch 'nan') { [double]$x.Groups[1].Value } else { [double]::NaN } }
$valid = (N 'climb_s') -ge 30 -and (N 'zrange') -ge 8
$r = [ordered]@{}
$wk = [regex]::Match($fr.Line, 'worst_kept=ctx\d+ \d+/\d+ = ([\d.]+) %')
$r.FR1 = $wk.Success -and [double]$wk.Groups[1].Value -ge 92
# amendment 1 (after run 1, before run 2; bars unchanged): drive and snaps judged on the applied pose vs the owner at
# that plan's sample time (app_*), not on the previous tick's plan vs this tick's target (one frame of motion)
$r.FR2 = (N 'rec_p95') -le 0.10 -and (N 'app_p95') -le 0.10 -and (N 'appz_p95') -le 0.10
$r.FR3 = (N 'app_snaps_per_min') -le 1.0
$r.FR4 = [bool]($link | Select-String '^S-link PASS')
"S-freerun L: VALID=$valid " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
if (-not $valid) { 'S-freerun INVALID (the host did not climb: FR0)' }
else { "S-freerun " + $(if ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }) }

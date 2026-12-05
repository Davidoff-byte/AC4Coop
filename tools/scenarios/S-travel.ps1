# S-travel ([Coop] TravelFollow, TravelKey: travel together; docs/v2/design/travel-together.md). Pre-registered 2026-12-01,
# before its first run. S-link from the Havana boot save with Coop.TravelFollow=2, Coop.RegroupKey=117, Coop.PartnerMarker=1,
# beside travel_rig.ps1: F the host fast-travels Havana -> sea through the world map (sea_route.ps1) and the guest follows;
# K the guest's follow is set to 1, the host fast-travels sea -> Havana (pilot: the hooked Travel), the guest is left behind
# and presses the regroup (pilot: the key's action); B the host fast-travels Havana -> sea (pilot) and the guest follows.
# Judged with tools\travel_judge.py (N = 120 s, M = 50 m):
#   F1/B1/K0   the host's travel was sent to the guest
#   F2/B2      the guest logs the receipt and a follow go within 65 s of it
#   F3/B3      within 120 s of the host's travel the guest is in the host's new world within 50 m of it, held 2 more lines (10 s)
#   K1         the guest logs the partner in another world after the K travel and does not follow
#   K2         the guest's regroup press goes there; within 120 s it is in the host's world within 50 m, held
#   C          0 crash contexts written in the run;  L  S-link PASS with the L6 reload exception
# Verdict: FAIL if C fails or a judged check is False; INVALID if a phase's host travel never ran (not judged); else PASS.
#   Run 1 (c90325b build 55D304CF): FAIL on K2 only (F1-3, B1-3, K0, K1, L, C True). The regroup travelled the guest to the
#   host's last destination (arrived 19 s after the press), but at sea the host's Jackdaw had sailed ~300 m off that point on
#   its own (no input) in the 90 s before: the travel lands at the destination, not at the partner.
#   Amendment 1 (before run 2): code: a regroup's cross-world travel ends with the regroup's own press once the partner's
#   body is here (sync/travel Chain); rig: the phases run F, K, B, with K on land (the guest left at sea, the host goes to
#   Havana, the guest regroups there) and B Havana -> sea followed. Checks, bars and the verdict rule unchanged.
#   tools\scenarios\S-travel.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 16,
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = Join-Path $env:TEMP 'stravel_rig.log'
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'travel_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
# S-link refusing to start (the shared rig taken by another run) must not leave our rig driving that run's copies (ee45acf)
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set @('Coop.TravelFollow=2', 'Coop.RegroupKey=117', 'Coop.PartnerMarker=1', 'Pilot.KeepFocus=1') }
catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-travel FAIL (no S-link roles)'; return }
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
$j = @(& py -3.14 (Join-Path $tools 'travel_judge.py') $lh $lj); $j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'F1', 'F2', 'F3', 'B1', 'B2', 'B3', 'K0', 'K1', 'K2') {
  $v = [regex]::Match($jl, "\b$n=(\w+)")
  if ($v.Success) { $r[$n] = $v.Groups[1].Value -eq 'True' }
}
$inv = [regex]::Match($jl, 'INVALID=([\w,]+)')
"S-travel L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash$(if ($inv.Success) { "; not judged: $($inv.Groups[1].Value)" }))"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C -or $falses) { 'FAIL' } elseif ($inv.Success) { "INVALID (phases $($inv.Groups[1].Value) not run)" } else { 'PASS' }
"S-travel " + $verdict

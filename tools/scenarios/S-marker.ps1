# S-marker ([Coop] PartnerMarker: the partner on the minimap and world map). Pre-registered 2026-12-01, before its first
# run. S-link from the Havana boot save, 7 min, with Coop.PartnerMarker=1; no inputs (both on foot at the checkpoint).
# Judged on both whole logs:
#   M1  each copy logs "[Marker] peer <p> marker on its body" within 90 s of its first "[Tick] in world" after the link
#   M2  no "[Marker] ... no marker" line on either copy
#   C   0 crash contexts;  L  S-link PASS with the L6 reload exception
#   Reported: UseLegacyMapMarkers, the number of re-keys. Not judged: whether the icon is visible (the owner's eye).
#   tools\scenarios\S-marker.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 7,
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set @('Coop.PartnerMarker=1')
$link | Select-Object -Last 6
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-marker FAIL (no S-link roles)'; return }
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
function FirstSec($path, $pattern) {
  $l = Select-String -Path $path -Pattern $pattern | Select-Object -First 1
  if (-not $l) { return $null }
  return [double]([regex]::Match($l.Line, '^\s*([0-9.]+)').Groups[1].Value)
}
$ok = $true
foreach ($p in @($lh, $lj)) {
  $inw = FirstSec $p '\[Tick\] in world'
  $mk = FirstSec $p '\[Marker\] peer \d+ marker on its body'
  $legacy = (Select-String -Path $p -Pattern 'UseLegacyMapMarkers=(\d)' | Select-Object -First 1)
  $rekeys = @(Select-String -Path $p -Pattern '\[Marker\] peer \d+ marker on').Count
  "$(Split-Path $p -Leaf): in world $inw, marker on body $mk, $($legacy.Line), marker adds $rekeys"
  if ($null -eq $inw -or $null -eq $mk -or ($mk - $inw) -gt 90) { $ok = $false }
}
$r.M1 = $ok
$r.M2 = -not (Select-String -Path $lh, $lj -Pattern '\[Marker\] .*no marker' -Quiet)
"S-marker L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
"S-marker " + $(if ($falses) { 'FAIL' } else { 'PASS' })

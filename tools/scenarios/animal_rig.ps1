# S-civ -Animals choreography (beside S-link). Written 2026-12-13, before its first run (amendment 2, civilian-relay.md s6).
#   W  both copies in the world ('[Tick] in world'), then 15 s
#   A  up to 120 s: the newest host line "[Stats] animal world role19=N nearest=D m at X Y Z" (every 5 s, AnimalRelay) with N > 0
#   T  if found and Z >= 1.0 (not at or under the sea surface): the host is teleported 3 m east of (X, Y), the guest 3 m west,
#      both at Z + 0.5; no inputs after that
# Prints "animal_rig: role19 N nearest D m at (X, Y, Z) -> teleported" or "animal_rig: NONE (<why>)". S-civ reads that line.
param([Parameter(Mandatory)][string]$Repo)
$gd = if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" }
$pilot = Join-Path $Repo 'tools\pilot.py'
$deadline = (Get-Date).AddMinutes(8)
$ps = @()
while ((Get-Date) -lt $deadline) {
  $ps = @(Get-Process AC4BFSP -ErrorAction SilentlyContinue | Sort-Object StartTime)
  if ($ps.Count -eq 2) {
    $inw = @($ps | Where-Object { $l = Join-Path $gd "phase1_log_$($_.Id).txt"; (Test-Path $l) -and (Select-String -Path $l -SimpleMatch '[Tick] in world' -Quiet) })
    if ($inw.Count -eq 2) { break }
  }
  Start-Sleep 3
}
if ($ps.Count -ne 2) { "animal_rig: NONE (no two copies in the world)"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 | Select-Object -Last 2 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
$lh = Join-Path $gd "phase1_log_$hostId.txt"
$hit = $null; $last = $null
$until = (Get-Date).AddSeconds(120)
while ((Get-Date) -lt $until) {
  $last = Select-String -Path $lh -Pattern '\[Stats\] animal world role19=(\d+) nearest=(-?[\d.]+) m at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' | Select-Object -Last 1
  if ($last -and [int]$last.Matches[0].Groups[1].Value -gt 0) { $hit = $last.Matches[0]; break }
  Start-Sleep 5
}
if (-not $hit) { "animal_rig: NONE (no role 19 entity in the host's world in 120 s; last: $(if ($last) { $last.Line.Trim() } else { 'no [Stats] animal line' }))"; return }
$n = $hit.Groups[1].Value; $d = $hit.Groups[2].Value
$x = [double]$hit.Groups[3].Value; $y = [double]$hit.Groups[4].Value; $z = [double]$hit.Groups[5].Value
if ($z -lt 1.0) { "animal_rig: NONE (nearest role 19 at ($x, $y, $z) is at or under the sea surface)"; return }
P $hostId teleport ($x + 3) $y ($z + 0.5) --yaw 180 | Select-Object -Last 1
P $guestId teleport ($x - 3) $y ($z + 0.5) | Select-Object -Last 1
"animal_rig: role19 $n nearest $d m at ($x, $y, $z) -> teleported"

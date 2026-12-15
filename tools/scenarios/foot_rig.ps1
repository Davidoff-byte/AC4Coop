# S-foot choreography (run by S-foot.ps1 beside S-link): once both copies are in the world, take both players off the
# helm (B: stop, B, B held 1.5 s; found 2026-11-28, frame "take wheel B"), teleport them onto the Dry Tortuga fort dock
# 4 m apart (-4035.4, 4087.2) / (-4031.4, 4087.2) (pilot teleport held there, land_3teleport frame), then walk the host
# (first copy) with stick patterns for -WalkSec while the guest stands. Game-only frames from the guest (pilot frame).
param([Parameter(Mandatory)][string]$Repo, [Parameter(Mandatory)][string]$Out, [int]$WalkSec = 300)
$pilot = Join-Path $Repo 'tools\pilot.py'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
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
if ($ps.Count -ne 2) { "foot_rig: no two copies in the world"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 | Select-Object -Last 2 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"foot_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }
Start-Sleep 6
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }
Start-Sleep 4
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 1.5 | Out-Null }
Start-Sleep 4
P $hostId teleport -4035.4 4087.2 3.0 | Select-Object -Last 1
P $guestId teleport -4031.4 4087.2 3.0 --yaw 180 | Select-Object -Last 1   # facing the host (row 1 = (cos y, sin y))
Start-Sleep 8
P $hostId status | Select-Object -First 2
P $guestId status | Select-Object -First 2
P $guestId frame --out "$Out`_guest_start.png"
$end = (Get-Date).AddSeconds($WalkSec)
$moves = @(@('0', '0.6', '--sec', '3'), @('0', '0', '--sec', '2'), @('0.6', '0', '--sec', '3'), @('0', '1', '--sec', '2', '--run'),
           @('0', '0', '--sec', '2'), @('-0.6', '0', '--sec', '3'), @('0', '-0.6', '--sec', '3'), @('0', '0', '--sec', '3'))
$i = 0; $shot = 0
while ((Get-Date) -lt $end) {
  $m = $moves[$i % $moves.Count]; $i++
  P $hostId stick @m | Out-Null
  if ($i % 16 -eq 8 -and $shot -lt 3) { $shot++; P $guestId frame --out "$Out`_guest_walk$shot.png" | Out-Null }
}
P $hostId status | Select-Object -First 2
"foot_rig: done, $i moves, $(Get-Date -Format HH:mm:ss)"

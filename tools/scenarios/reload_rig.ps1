# S-reload choreography (beside S-link, Coop.Avatar=2 and Coop.Guards=1): both players off the helm and onto the Dry
# Tortuga fort dock 4 m apart (as combat_rig.ps1); once each copy shows the other's body, the host's player falls
# from 150 m (teleport straight up) so the engine reloads its checkpoint, then the guest's player does the same 75 s
# later. After each step it copies both copies' last "[Stats] avatar" lines as "mark <tag> host|guest: ...".
param([Parameter(Mandatory)][string]$Repo, [double]$FallZ = 150, [int]$Settle = 75)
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
if ($ps.Count -ne 2) { "reload_rig: no two copies in the world"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"reload_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }; Start-Sleep 6
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }; Start-Sleep 4
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 1.5 | Out-Null }; Start-Sleep 4
P $hostId teleport -4035.4 4087.2 3.0 | Select-Object -Last 1
P $guestId teleport -4031.4 4087.2 3.0 --yaw 180 | Select-Object -Last 1
function Mark($tag) {
  foreach ($r in @(@('host', $hostId), @('guest', $guestId))) {
    $l = Get-Content (Join-Path $gd "phase1_log_$($r[1]).txt") | Select-String '\[Stats\] avatar peer=' | Select-Object -Last 1
    "mark $tag $($r[0]): $(if ($l) { $l.Line.Substring($l.Line.IndexOf('[Stats]')) } else { '(no [Stats] avatar line)' })"
  }
}
Start-Sleep 25   # both bodies spawned (each copy spawns the other's 1 s after a stable stream)
Mark 'R0'
"host fall from z $FallZ at $(Get-Date -Format HH:mm:ss): $(P $hostId teleport -4035.4 4087.2 $FallZ | Select-Object -Last 1)"
Start-Sleep $Settle
Mark 'R1'
"guest fall from z $FallZ at $(Get-Date -Format HH:mm:ss): $(P $guestId teleport -4031.4 4087.2 $FallZ | Select-Object -Last 1)"
Start-Sleep $Settle
Mark 'R2'
"reload_rig: done, $(Get-Date -Format HH:mm:ss)"
Start-Sleep 10   # the last stats lines, then end the run early (S-boot polls this file every 5 s)
Set-Content (Join-Path $env:TEMP 'ac4_rig.stop') "reload_rig done"

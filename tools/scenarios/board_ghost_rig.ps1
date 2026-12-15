# S-board-ghost choreography (beside S-link; written 2026-12-01 before its first run). Havana boot save.
#   0   both copies fast travel to the sea point (tools\sea_route.ps1), each arrives at its helm; "at sea host|guest"
#   W   60 s (each builds the other's ghost)
#   G   the guest leaves its wheel (hold B 1.5 s: "a hold of B releases the wheel", sea_aboard_rig.ps1), 4 s
#   S   the host raises sail one step (tap A), sails 15 s
#   B   the guest boards the host's ghost: pilot `teleport --board 1.5 1.0 1.0` (sync/walkship TestBoard mode 2: its own-ship
#       spot + 1.5 m to the side, 1 m forward, 1 m up, on the ghost); "board guest at HH:mm:ss" and the pilot's answer
#   H   70 s (the host keeps sailing)
#   L   the guest leaves: pilot `teleport --ghost 14 0 1` (mode 3: 14 m off the ghost's side, in the sea); 20 s
#   E   the host lowers sail one step (tap B), 5 s
# Prints "at sea ...", the phase lines with log line counts, and writes the stop file.
param([Parameter(Mandatory)][string]$Repo)
$tools = Join-Path $Repo 'tools'
$pilot = Join-Path $tools 'pilot.py'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'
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
if ($ps.Count -ne 2) { "board_ghost_rig: no two copies in the world"; Set-Content $stopFile "board_ghost_rig: no two copies"; return }
Start-Sleep 15
$hostId = $ps[0].Id; $guestId = $ps[1].Id
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
function Pos($id) { $m = [regex]::Match("$(P $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)'); if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value) } else { $null } }
"board_ghost_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in $hostId, $guestId) { P $id stick 0 0.3 --sec 0.4 | Out-Null; Start-Sleep 1 }
$route = @(& (Join-Path $tools 'sea_route.ps1') $hostId $guestId 2>&1); $route | ForEach-Object { "  route: $_" }
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) {
  $p = Pos $r[1]
  $sea = $p -and $p[0] -lt -4300 -and $p[0] -gt -5000 -and $p[1] -gt 2300 -and $p[1] -lt 2700
  "at sea $($r[0]): $(if ($sea) { 'yes' } else { 'no' }) pos=($($p -join ', '))"
}
"phase W at $(Get-Date -Format HH:mm:ss)"; Start-Sleep 60
"phase G at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId)"
P $guestId tap B --sec 1.5 | Out-Null
Start-Sleep 4
"phase S at $(Get-Date -Format HH:mm:ss) hostLogLine $(LogLines $hostId)"
P $hostId tap A --sec 0.15 | Out-Null
Start-Sleep 15
$h = Pos $hostId; $g = Pos $guestId
"  before board: host ($($h -join ', ')) guest ($($g -join ', '))"
$b = @(P $guestId teleport 1.5 1.0 1.0 --board)
$b | ForEach-Object { "  pilot: $_" }
"board guest at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId)"
Start-Sleep 70
$h = Pos $hostId; $g = Pos $guestId
"  after hold: host ($($h -join ', ')) guest ($($g -join ', '))"
$l = @(P $guestId teleport 14 0 1 --ghost)
$l | ForEach-Object { "  pilot: $_" }
"leave guest at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId)"
Start-Sleep 20
$h = Pos $hostId; $g = Pos $guestId
"  after leave: host ($($h -join ', ')) guest ($($g -join ', '))"
P $hostId tap B --sec 0.15 | Out-Null
Start-Sleep 5
"phase E at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Start-Sleep 3
"board_ghost_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "board_ghost_rig done"

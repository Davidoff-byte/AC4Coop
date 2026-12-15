# S-sea-ghost choreography (phase 4b, beside S-link). Written 2026-11-30, before its first run:
#   0  both copies fast travel to the sea point north of Havana (tools\sea_route.ps1, OCR-steered; up to 2 retries each)
#   W  60 s: each copy builds its Jackdaw for the other's stream
#   S  240 s measured: the host sails (left stick forward 1 s = more sail) and turns left / right 4 s every 30 s; the guest
#      stays at its helm
# Prints "at sea host|guest: yes|no", "phase S at ... guestLogLine N hostLogLine M", "phase E at ...".
param([Parameter(Mandatory)][string]$Repo)
$tools = Join-Path $Repo 'tools'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'
$pilotPy = Join-Path $tools 'pilot.py'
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
if ($ps.Count -ne 2) { "sea_ghost_rig: no two copies in the world"; Set-Content $stopFile "sea_ghost_rig: no two copies"; return }
Start-Sleep 15
$hostId = $ps[0].Id; $guestId = $ps[1].Id
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
"sea_ghost_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in $hostId, $guestId) { & py -3.14 $pilotPy --pid $id stick 0 0.3 --sec 0.4 2>&1 | Out-Null; Start-Sleep 1 }
try { Add-Type -AssemblyName Microsoft.VisualBasic; [Microsoft.VisualBasic.Interaction]::AppActivate($guestId) } catch {}
Start-Sleep 2
$route = @(& (Join-Path $tools 'sea_route.ps1') $hostId $guestId 2>&1); $route | ForEach-Object { "  route: $_" }
$miss = @($route | Where-Object { $_ -match '^(\d+) NOT AT SEA' } | ForEach-Object { [int]([regex]::Match($_, '^(\d+)').Groups[1].Value) })
for ($try = 1; $try -le 2 -and $miss.Count; ++$try) {
  $next = @()
  foreach ($id in $miss) {
    "  retry $try for $id"
    try { [Microsoft.VisualBasic.Interaction]::AppActivate($id) } catch {}
    Start-Sleep 1
    foreach ($k in 1, 2) { & py -3.14 $pilotPy --pid $id tap B --sec 0.15 2>&1 | Out-Null; Start-Sleep 1 }
    $r = @(& (Join-Path $tools 'sea_route.ps1') $id 2>&1); $r | ForEach-Object { "  route: $_" }
    if ($r | Where-Object { $_ -match '^\d+ NOT AT SEA' }) { $next += $id }
  }
  $miss = $next
}
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) {
  $m = [regex]::Match("$(& py -3.14 $pilotPy --pid $r[1] status 2>&1)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  $sea = $m.Success -and [double]$m.Groups[1].Value -lt -4300 -and [double]$m.Groups[1].Value -gt -5000 -and [double]$m.Groups[2].Value -gt 2300 -and [double]$m.Groups[2].Value -lt 2700
  "at sea $($r[0]): $(if ($sea) { 'yes' } else { 'no' }) pos=($($m.Groups[1].Value), $($m.Groups[2].Value), $($m.Groups[3].Value))"
}
"phase W at $(Get-Date -Format HH:mm:ss)"; Start-Sleep 60
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
try { [Microsoft.VisualBasic.Interaction]::AppActivate($hostId) } catch {}
& py -3.14 $pilotPy --pid $hostId stick 0 1 --sec 1.0 2>&1 | Out-Null   # more sail
$t0 = Get-Date; $k = 0
while (((Get-Date) - $t0).TotalSeconds -lt 236) {
  Start-Sleep 26
  $x = if ($k % 2) { 1 } else { -1 }; ++$k
  & py -3.14 $pilotPy --pid $hostId stick $x 0 --sec 4 2>&1 | Out-Null
}
"phase E at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Start-Sleep 3
"sea_ghost_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "sea_ghost_rig done"

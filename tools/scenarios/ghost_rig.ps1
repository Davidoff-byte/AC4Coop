# S-ghost-build choreography (phase 4b-E, beside S-link). Written 2026-11-30, before its first run:
#   0  both copies fast travel to the sea point north of Havana (tools\sea_route.ps1, OCR-steered; up to 2 retries each)
#   B  the guest's [Dev] PeerShipTest builds a Jackdaw 30 s after its helm, checks it, removes it, builds a second one;
#      the rig waits up to 4 min for "[Ghost] second build alive" (or the test's own failure line)
#   F  the world change with the second Jackdaw alive: the guest fast travels again through the same map route; the rig
#      waits 40 s and reports the guest's world reloads before and after, and whether its process is alive
# Prints "at sea host|guest: yes|no", "ghost: ...", "world change: ...", "phase E at ...".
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
if ($ps.Count -ne 2) { "ghost_rig: no two copies in the world"; Set-Content $stopFile "ghost_rig: no two copies"; return }
Start-Sleep 15
$hostId = $ps[0].Id; $guestId = $ps[1].Id
$lj = Join-Path $gd "phase1_log_$guestId.txt"
"ghost_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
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
"phase B at $(Get-Date -Format HH:mm:ss)"
$until = (Get-Date).AddMinutes(4); $outcome = 'timeout'
while ((Get-Date) -lt $until) {
  if (-not (Get-Process -Id $guestId -ErrorAction SilentlyContinue)) { $outcome = 'guest exited'; break }
  if (Select-String -Path $lj -SimpleMatch '[Ghost] second build alive' -Quiet) { $outcome = 'second build alive'; break }
  if (Select-String -Path $lj -Pattern '\[Ghost\] build \d+: no Jackdaw|\[Ghost\] test needs' -Quiet) { $outcome = 'test failed'; break }
  Start-Sleep 3
}
"ghost: $outcome at $(Get-Date -Format HH:mm:ss)"
if ($outcome -eq 'second build alive') {
  $before = @(Select-String -Path $lj -SimpleMatch 'world was reloaded').Count
  try { [Microsoft.VisualBasic.Interaction]::AppActivate($guestId) } catch {}
  $r = @(& (Join-Path $tools 'sea_route.ps1') $guestId 2>&1); $r | ForEach-Object { "  route: $_" }
  Start-Sleep 40
  $alive = [bool](Get-Process -Id $guestId -ErrorAction SilentlyContinue)
  $after = @(Select-String -Path $lj -SimpleMatch 'world was reloaded').Count
  $travelled = [bool]($r | Where-Object { $_ -match 'cursor \d+ on target' }) -and -not ($r | Where-Object { $_ -match 'still open after the confirm|never on' })
  "world change: fast travel confirmed $travelled, guest world reloads $before -> $after, guest alive $alive at $(Get-Date -Format HH:mm:ss)"
}
Start-Sleep 20
"phase E at $(Get-Date -Format HH:mm:ss)"
Start-Sleep 3
"ghost_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "ghost_rig done"

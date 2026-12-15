# S-forts choreography (beside S-link). Written 2026-12-01, before the first S-forts run:
#   0  both copies fast travel to the sea point north of Havana (tools\sea_route.ps1; up to 2 retries each)
#   T  each copy's Jackdaw is moved by the test pilot (`pilot.py teleport X Y 0 --ship`) to the park point (-ParkX, -ParkY)
#      in hops of at most -HopM metres, 8 s apart (the host at the point, the guest -GuestOffsetM metres east of it);
#      "at fort host|guest: yes|no" = the player within 150 m of its target after the last hop
#   W  -WaitSec s: the ghosts build, the census sees the fort (amendment 3: each ship kept within 80 m of its park point)
#   S  -SoakSec s measured, no inputs (a copy whose player frames stall 20 s gets B, as sea_aboard_rig -Follow)
#   F  end marker
# Prints "phase S|F at ... guestLogLine N hostLogLine M".
param([Parameter(Mandatory)][string]$Repo, [Parameter(Mandatory)][string]$LockTag, [Parameter(Mandatory)][double]$ParkX, [Parameter(Mandatory)][double]$ParkY,
      [double]$HopM = 1500, [double]$GuestOffsetM = 60, [int]$WaitSec = 60, [int]$SoakSec = 600)
$tools = Join-Path $Repo 'tools'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'
$pilotPy = Join-Path $tools 'pilot.py'
$deadline = (Get-Date).AddMinutes(8)
$ps = @()
while ((Get-Date) -lt $deadline) {
  $ps = @(Get-Process AC4BFSP -ErrorAction SilentlyContinue | Sort-Object StartTime)
  # only the copies of our own run: S-boot writes the rig lock with its -Asi path (2026-12-01: a forts_rig left behind
  # when its S-boot lost the lock race drove another session's two copies)
  $own = $LockTag -and (Test-Path 'D:\AC4-RE\rig.lock') -and ("$(Get-Content 'D:\AC4-RE\rig.lock' -ErrorAction SilentlyContinue)" -like "*$LockTag*")
  if ($ps.Count -eq 2 -and $own) {
    $inw = @($ps | Where-Object { $l = Join-Path $gd "phase1_log_$($_.Id).txt"; (Test-Path $l) -and (Select-String -Path $l -SimpleMatch '[Tick] in world' -Quiet) })
    if ($inw.Count -eq 2) { break }
  }
  Start-Sleep 3
}
if ($ps.Count -ne 2 -or -not $own) { "forts_rig: no two copies of our run in the world"; if (("$(Get-Content 'D:\AC4-RE\rig.lock' -ErrorAction SilentlyContinue)" -like "*$LockTag*")) { Set-Content $stopFile "forts_rig: no two copies" }; return }
Start-Sleep 15
$hostId = $ps[0].Id; $guestId = $ps[1].Id
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function Focus($id) { try { [Microsoft.VisualBasic.Interaction]::AppActivate($id) } catch {} }
function Pos($id) {
  $m = [regex]::Match("$(& py -3.14 $pilotPy --pid $id status 2>&1)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value) } else { $null }
}
# Amendment 3 (S-forts run 3: the guest's Jackdaw drifted ~550 m in 5 min and its copy unloaded the towers): a ship whose
# player is more than 80 m from its park point is teleported back to it (checked every 10 s in W and S)
$parked = @{}
function KeepParked([int]$id, [string]$who) {
  if (-not $parked.ContainsKey($id)) { return }
  $t = $parked[$id]; $p = Pos $id
  if (-not $p) { return }
  $d = [math]::Sqrt([math]::Pow($p[0] - $t[0], 2) + [math]::Pow($p[1] - $t[1], 2))
  if ($d -gt 80) { "  $(Get-Date -Format HH:mm:ss) $who drifted $([int]$d) m: ship back to ($($t[0]), $($t[1])): $(& py -3.14 $pilotPy --pid $id teleport $t[0] $t[1] 0 --ship 2>&1 | Select-Object -First 1)" }
}
function WaitParked([int]$sec, [int[]]$ids) {
  $end = (Get-Date).AddSeconds($sec)
  while ((Get-Date) -lt $end) { foreach ($i in $ids) { KeepParked $i $(if ($i -eq $hostId) { 'host' } else { 'guest' }) }; Start-Sleep 10 }
}
"forts_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in $hostId, $guestId) { & py -3.14 $pilotPy --pid $id stick 0 0.3 --sec 0.4 2>&1 | Out-Null; Start-Sleep 1 }
try { Add-Type -AssemblyName Microsoft.VisualBasic; Focus $guestId } catch {}
Start-Sleep 2
$route = @(& (Join-Path $tools 'sea_route.ps1') $hostId $guestId 2>&1); $route | ForEach-Object { "  route: $_" }
$miss = @($route | Where-Object { $_ -match '^(\d+) NOT AT SEA' } | ForEach-Object { [int]([regex]::Match($_, '^(\d+)').Groups[1].Value) })
for ($try = 1; $try -le 2 -and $miss.Count; ++$try) {
  $next = @()
  foreach ($id in $miss) {
    "  retry $try for $id"
    Focus $id; Start-Sleep 1
    foreach ($k in 1, 2) { & py -3.14 $pilotPy --pid $id tap B --sec 0.15 2>&1 | Out-Null; Start-Sleep 1 }
    $r = @(& (Join-Path $tools 'sea_route.ps1') $id 2>&1); $r | ForEach-Object { "  route: $_" }
    if ($r | Where-Object { $_ -match '^\d+ NOT AT SEA' }) { $next += $id }
  }
  $miss = $next
}
foreach ($r in @(@('host', $hostId, 0.0), @('guest', $guestId, $GuestOffsetM))) {
  $id = $r[1]; $tx = $ParkX + $r[2]; $ty = $ParkY
  $parked[$id] = @($tx, $ty)
  $p = Pos $id
  if (-not $p) { "  $($r[0]): no position, no hops"; continue }
  $dx = $tx - $p[0]; $dy = $ty - $p[1]; $d = [math]::Sqrt($dx * $dx + $dy * $dy); $n = [math]::Max(1, [math]::Ceiling($d / $HopM))
  for ($k = 1; $k -le $n; ++$k) {
    $hx = [math]::Round($p[0] + $dx * $k / $n, 1); $hy = [math]::Round($p[1] + $dy * $k / $n, 1)
    $t = "$(& py -3.14 $pilotPy --pid $id teleport $hx $hy 0 --ship 2>&1 | Select-Object -First 1)"
    "  hop $k/$n $($r[0]) ship to ($hx, $hy): $t"
    Start-Sleep 8
  }
}
Start-Sleep 5
foreach ($r in @(@('host', $hostId, 0.0), @('guest', $guestId, $GuestOffsetM))) {
  $p = Pos $r[1]; $tx = $ParkX + $r[2]
  $ok = $p -and [math]::Sqrt([math]::Pow($p[0] - $tx, 2) + [math]::Pow($p[1] - $ParkY, 2)) -lt 150
  "at fort $($r[0]): $(if ($ok) { 'yes' } else { 'no' }) pos=($(if ($p) { $p -join ', ' }))"
}
"phase W at $(Get-Date -Format HH:mm:ss)"; WaitParked $WaitSec @($hostId, $guestId)
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
$t0 = Get-Date; $nextStallCheck = 5; $lastFrame = @{}; $stallN = @{ $hostId = 0; $guestId = 0 }
while (((Get-Date) - $t0).TotalSeconds -lt $SoakSec) {
  $s = ((Get-Date) - $t0).TotalSeconds
  if (-not ((Get-Process -Id $hostId -ErrorAction SilentlyContinue) -and (Get-Process -Id $guestId -ErrorAction SilentlyContinue))) { "  S+$([int]$s) s: a copy is gone"; break }
  if ($s -ge $nextStallCheck) {
    $nextStallCheck = $s + 10
    foreach ($id in $hostId, $guestId) { KeepParked $id $(if ($id -eq $hostId) { 'host' } else { 'guest' }) }
    foreach ($id in $hostId, $guestId) {
      $fm = [regex]::Match("$(& py -3.14 $pilotPy --pid $id status 2>&1)", 'frame=(\d+)')
      $fr = if ($fm.Success) { [long]$fm.Groups[1].Value } else { -1 }
      if ($fr -ge 0 -and $fr -eq $lastFrame[$id]) { $stallN[$id] = 1 + $stallN[$id] } else { $stallN[$id] = 0 }
      $lastFrame[$id] = $fr
      if ($stallN[$id] -ge 2) {
        "  S+$([int]$s) s: $(if ($id -eq $hostId) { 'host' } else { 'guest' }) stalled (frame $fr for 20 s, a menu): B"
        Focus $id; & py -3.14 $pilotPy --pid $id tap B --sec 0.15 2>&1 | Out-Null
        $stallN[$id] = 0
      }
    }
  }
  Start-Sleep 2
}
"phase F at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) { "end $($r[0]) pos=($((Pos $r[1]) -join ', '))" }
Start-Sleep 3
"forts_rig done at $(Get-Date -Format HH:mm:ss)"
if (("$(Get-Content 'D:\AC4-RE\rig.lock' -ErrorAction SilentlyContinue)" -like "*$LockTag*")) { Set-Content $stopFile "forts_rig done" }   # never end another run

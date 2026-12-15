# S-fortcapture choreography (beside S-link). Written 2026-12-01, before the first S-fortcapture run:
#   0  both copies to the sea point (sea_route), each Jackdaw teleported to the park point (as forts_rig.ps1)
#   D  the towers fall (the host's dev test; Dev.FortTestHitSec): wait until the host logs the fort's naval end (its
#      FortIsDestroyed, or its manager out of the world, or a census "destroyed 1"; at most -DestroyWaitSec s), then 15 s
#   K  "phase K": the host goes ashore: its Jackdaw to (-ShoreX, -ShoreY) (water in the scouting run, ~355 m north of the
#      fort's centre), B held 1.5 s (leave the wheel), the ground
#      under the fort's centre (pilot ground) and Edward teleported onto it (+0.5 m; no ground hit: onto the tower nearest
#      the centre, +1.5 m); then 3 rounds, 10 s apart: every character within -KillR m of Edward that is not the player is
#      given pilot lifehit <ent> 100000
#   S  "phase S": -ObserveSec s, no inputs; F: end
# Prints "phase K|S|F at ... guestLogLine N hostLogLine M", "ashore: ...", "kill <ent> ...".
param([Parameter(Mandatory)][string]$Repo, [Parameter(Mandatory)][string]$LockTag, [Parameter(Mandatory)][double]$ParkX, [Parameter(Mandatory)][double]$ParkY,
      [Parameter(Mandatory)][double]$FortX, [Parameter(Mandatory)][double]$FortY,
      [double]$ShoreX = -6470, [double]$ShoreY = 1150, [double]$HopM = 1500, [double]$GuestOffsetM = 60, [int]$DestroyWaitSec = 480, [double]$KillR = 80, [int]$ObserveSec = 150)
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
if ($ps.Count -ne 2 -or -not $own) { "fortcapture_rig: no two copies of our run in the world"; if (("$(Get-Content 'D:\AC4-RE\rig.lock' -ErrorAction SilentlyContinue)" -like "*$LockTag*")) { Set-Content $stopFile "fortcapture_rig: no two copies" }; return }
Start-Sleep 15
$hostId = $ps[0].Id; $guestId = $ps[1].Id
$hostLog = Join-Path $gd "phase1_log_$hostId.txt"
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function Focus($id) { try { [Microsoft.VisualBasic.Interaction]::AppActivate($id) } catch {} }
function P { & py -3.14 $pilotPy @args 2>&1 }
function Pos($id) {
  $m = [regex]::Match("$(P --pid $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value, [double]$m.Groups[3].Value) } else { $null }
}
# Amendment 3 (S-forts run 3: the guest's Jackdaw drifted ~550 m in 5 min and its copy unloaded the towers): a ship whose
# player is more than 80 m from its park point is teleported back to it (checked every 10 s in D, and for the guest in K and S)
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
"fortcapture_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in $hostId, $guestId) { P --pid $id stick 0 0.3 --sec 0.4 | Out-Null; Start-Sleep 1 }
try { Add-Type -AssemblyName Microsoft.VisualBasic; Focus $guestId } catch {}
Start-Sleep 2
$route = @(& (Join-Path $tools 'sea_route.ps1') $hostId $guestId 2>&1); $route | ForEach-Object { "  route: $_" }
$miss = @($route | Where-Object { $_ -match '^(\d+) NOT AT SEA' } | ForEach-Object { [int]([regex]::Match($_, '^(\d+)').Groups[1].Value) })
for ($try = 1; $try -le 2 -and $miss.Count; ++$try) {
  $next = @()
  foreach ($id in $miss) {
    "  retry $try for $id"
    Focus $id; Start-Sleep 1
    foreach ($k in 1, 2) { P --pid $id tap B --sec 0.15 | Out-Null; Start-Sleep 1 }
    $r = @(& (Join-Path $tools 'sea_route.ps1') $id 2>&1); $r | ForEach-Object { "  route: $_" }
    if ($r | Where-Object { $_ -match '^\d+ NOT AT SEA' }) { $next += $id }
  }
  $miss = $next
}
foreach ($r in @(@('guest', $guestId, $GuestOffsetM), @('host', $hostId, 0.0))) {   # the guest first: the host's census starts the hits
  $id = $r[1]; $tx = $ParkX + $r[2]; $ty = $ParkY
  $parked[$id] = @($tx, $ty)
  $p = Pos $id
  if (-not $p) { "  $($r[0]): no position, no hops"; continue }
  $dx = $tx - $p[0]; $dy = $ty - $p[1]; $d = [math]::Sqrt($dx * $dx + $dy * $dy); $n = [math]::Max(1, [math]::Ceiling($d / $HopM))
  for ($k = 1; $k -le $n; ++$k) {
    $hx = [math]::Round($p[0] + $dx * $k / $n, 1); $hy = [math]::Round($p[1] + $dy * $k / $n, 1)
    "  hop $k/$n $($r[0]) ship to ($hx, $hy): $(P --pid $id teleport $hx $hy 0 --ship | Select-Object -First 1)"
    Start-Sleep 8
  }
}
Start-Sleep 5
foreach ($r in @(@('host', $hostId, 0.0), @('guest', $guestId, $GuestOffsetM))) {
  $p = Pos $r[1]; $tx = $ParkX + $r[2]
  $ok = $p -and [math]::Sqrt([math]::Pow($p[0] - $tx, 2) + [math]::Pow($p[1] - $ParkY, 2)) -lt 150
  "at fort $($r[0]): $(if ($ok) { 'yes' } else { 'no' }) pos=($(if ($p) { $p -join ', ' }))"
}
"phase D at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
$t0 = Get-Date; $destroyed = $false
while (((Get-Date) - $t0).TotalSeconds -lt $DestroyWaitSec) {
  # the naval end: FortIsDestroyed 1 or the manager out of the world (S-forts run 4), or a census "destroyed 1"
  if (Select-String -Path $hostLog -Pattern '\[Fort\] fort .* (destroyed 1 |destroyed \(FortIsDestroyed 1\)|left the world)' -Quiet) { $destroyed = $true; break }
  foreach ($i in $hostId, $guestId) { KeepParked $i $(if ($i -eq $hostId) { 'host' } else { 'guest' }) }
  Start-Sleep 5
}
"towers down on the host: $(if ($destroyed) { 'yes' } else { 'no' }) after $([int]((Get-Date) - $t0).TotalSeconds) s"
WaitParked 15 @($hostId, $guestId)
"phase K at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Focus $hostId
"  host ship to ($ShoreX, $ShoreY): $(P --pid $hostId teleport $ShoreX $ShoreY 0 --ship | Select-Object -First 1)"
Start-Sleep 8
P --pid $hostId tap B --sec 1.5 | Out-Null; Start-Sleep 3
# amendment 1 (S-fortcapture run 1): the probe searches z 0..80 (run 1 asked 57..63 m, pilot ground's --half 3, and
# found nothing); candidates: the fort's centre, then each tower's spot (the census' last positions), nearest first
$cands = @(,@($FortX, $FortY))
$tw = @(Select-String -Path $hostLog -Pattern '\[Fort\] track tower at ([-\d.]+) ([-\d.]+) ([-\d.]+) ' | Select-Object -Last 8 | ForEach-Object {
  ,@([double]$_.Matches[0].Groups[1].Value, [double]$_.Matches[0].Groups[2].Value) })
$cands += @($tw | Sort-Object { [math]::Pow($_[0] - $FortX, 2) + [math]::Pow($_[1] - $FortY, 2) })
$tx = $null
foreach ($c in $cands) {
  $g = "$(P --pid $hostId ground $c[0] $c[1] 40 --half 40)"
  "  ground at ($($c[0]), $($c[1])): $g"
  $gm = [regex]::Match($g, 'ground z=([-\d.]+)')
  if ($gm.Success -and [double]$gm.Groups[1].Value -gt 1.0) { $tx = $c[0]; $ty = $c[1]; $tz = [double]$gm.Groups[1].Value + 1.0; break }
}
$reloads0 = @(Select-String -Path $hostLog -SimpleMatch '[Tick] left world').Count
if ($null -eq $tx) { "  no ground found at the fort: Edward stays aboard" }
else { "  Edward to ($tx, $ty, $tz): $(P --pid $hostId teleport $tx $ty $tz | Select-Object -Last 1)" }
Start-Sleep 5
"ashore: host pos=($((Pos $hostId) -join ', '))"
for ($round = 1; $round -le 3 -and $null -ne $tx; ++$round) {
  $scan = @(P --pid $hostId scan --r $KillR)
  "  round ${round}: $($scan | Select-Object -First 1)"
  foreach ($line in $scan) {
    $m = [regex]::Match($line, '^\s*([\d.]+) m\s+ent=([0-9A-F]{8}) kind=(\d) role=(\d+)\((\w+)\)')
    if (-not $m.Success -or $line -match '<PLAYER>') { continue }
    if ($m.Groups[5].Value -in @('Pirate', 'NavalNPC')) { continue }   # our own crew (run 1 killed ours)
    if (@(Select-String -Path $hostLog -SimpleMatch '[Tick] left world').Count -ne $reloads0) { "  the host's world reloaded: no more kills"; $round = 99; break }
    KeepParked $guestId 'guest'
    "  kill $($m.Groups[2].Value) at $($m.Groups[1].Value) m kind $($m.Groups[3].Value) role $($m.Groups[5].Value): $(P --pid $hostId lifehit $($m.Groups[2].Value) 100000 | Select-Object -Last 1)"
  }
  Start-Sleep 10
}
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
WaitParked $ObserveSec @($guestId)
"phase F at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) { "end $($r[0]) pos=($((Pos $r[1]) -join ', '))" }
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) { P --pid $r[1] frame --out (Join-Path $env:TEMP "sfortcapture_$($r[0]).png") | Out-Null }
Start-Sleep 3
"fortcapture_rig done at $(Get-Date -Format HH:mm:ss)"
if (("$(Get-Content 'D:\AC4-RE\rig.lock' -ErrorAction SilentlyContinue)" -like "*$LockTag*")) { Set-Content $stopFile "fortcapture_rig done" }   # never end another run

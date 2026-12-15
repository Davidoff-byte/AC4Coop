# S-appearance choreography (beside S-link). Written 2026-12-01, before its first run; derived from sea_aboard_rig.ps1:
#   0  both copies fast travel to the sea point north of Havana (tools\sea_route.ps1; up to 2 retries each)
#   W  60 s: each copy builds its ghost of the other's Jackdaw (the control builds: the look waits Dev.PeerShipLookAfterSec)
#   S  -SoakSec s measured, both at their helms, no fire: every 10 s one ship (alternating) steers toward the other when
#      they are over 200 m apart, else circles left 4 s (sea_aboard_rig -Follow); a copy whose player frames stop for 20 s
#      gets B (a menu)
#   P  after S, NOT measured: the ships are brought together and frames are taken for the owner's eye: the guest 4 times
#      8 s apart while it circles (its ghost of the host's Jackdaw may be in view), the host once (its own Jackdaw)
# Prints "at sea host|guest: yes|no", "phase S|P at ... guestLogLine N hostLogLine M", "frame <name>: <path> (<result>)".
param([Parameter(Mandatory)][string]$Repo, [string]$FrameDir = $(Join-Path $env:TEMP 'sappearance_frames'), [int]$SoakSec = 300)
$tools = Join-Path $Repo 'tools'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'
$pilotPy = Join-Path $tools 'pilot.py'
New-Item -ItemType Directory -Force $FrameDir | Out-Null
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
if ($ps.Count -ne 2) { "appearance_rig: no two copies in the world"; Set-Content $stopFile "appearance_rig: no two copies"; return }
Start-Sleep 15
$hostId = $ps[0].Id; $guestId = $ps[1].Id
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function Focus($id) { try { [Microsoft.VisualBasic.Interaction]::AppActivate($id) } catch {} }
function Stick($id, $x, $y, $sec) { & py -3.14 $pilotPy --pid $id stick $x $y --sec $sec 2>&1 | Out-Null }
function Frame($id, $name) {
  $p = Join-Path $FrameDir "$name.png"
  $r = "$(& py -3.14 $pilotPy --pid $id frame --out $p 2>&1)"
  "frame ${name}: $p ($(if (Test-Path $p) { 'written' } else { "none: $r" }))"
}
$navLast = @{}
function ShipNav($id) {
  $t = "$(& py -3.14 $pilotPy --pid $id status 2>&1)"
  $m = [regex]::Match($t, 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)\s+row0=\([-\d.]+,[-\d.]+,[-\d.]+\) row1=\(([-\d.]+),([-\d.]+),[-\d.]+\)')
  if (-not $m.Success) { return $null }
  $x = [double]$m.Groups[1].Value; $y = [double]$m.Groups[2].Value; $hx = [double]$m.Groups[4].Value; $hy = [double]$m.Groups[5].Value; $src = 'facing'
  $l = $navLast[$id]
  if ($l -and ((Get-Date) - $l.T).TotalSeconds -lt 30) {
    $mx = $x - $l.X; $my = $y - $l.Y; $mv = [math]::Sqrt($mx * $mx + $my * $my)
    if ($mv -gt 10) { $hx = $mx / $mv; $hy = $my / $mv; $src = 'motion' }
  }
  $navLast[$id] = @{ X = $x; Y = $y; T = (Get-Date) }
  $hl = [math]::Sqrt($hx * $hx + $hy * $hy); if ($hl -lt 0.1) { return $null }
  [pscustomobject]@{ X = $x; Y = $y; Hx = $hx / $hl; Hy = $hy / $hl; Src = $src }
}
# one follow step: $me steers toward $ot beyond 200 m, else circles left 4 s; returns the distance (-1 unknown)
function FollowStep($me, $ot) {
  $a = ShipNav $me; $b = ShipNav $ot
  if (-not ($a -and $b)) { return -1 }
  $dx = $b.X - $a.X; $dy = $b.Y - $a.Y; $dist = [math]::Sqrt($dx * $dx + $dy * $dy)
  if ($dist -gt 200) {
    $ang = [math]::Atan2($a.Hx * $dy - $a.Hy * $dx, $a.Hx * $dx + $a.Hy * $dy) * 180 / [math]::PI   # + = the other is to the left
    if ([math]::Abs($ang) -gt 15) { Focus $me; Stick $me $(if ($ang -gt 0) { -1 } else { 1 }) 0 ([math]::Round([math]::Min(8, 1 + [math]::Abs($ang) / 30), 1)) }
  } else { Focus $me; Stick $me -1 0 4 }
  $dist
}
"appearance_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in $hostId, $guestId) { Stick $id 0 0.3 0.4; Start-Sleep 1 }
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
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) {
  $m = [regex]::Match("$(& py -3.14 $pilotPy --pid $r[1] status 2>&1)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  $sea = $m.Success -and [double]$m.Groups[1].Value -lt -4300 -and [double]$m.Groups[1].Value -gt -5000 -and [double]$m.Groups[2].Value -gt 2300 -and [double]$m.Groups[2].Value -lt 2700
  "at sea $($r[0]): $(if ($sea) { 'yes' } else { 'no' }) pos=($($m.Groups[1].Value), $($m.Groups[2].Value), $($m.Groups[3].Value))"
}
"phase W at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"; Start-Sleep 60
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
foreach ($id in $hostId, $guestId) { Focus $id; & py -3.14 $pilotPy --pid $id tap A --sec 0.15 2>&1 | Out-Null; Start-Sleep 1 }   # some sail, so the steering moves them
$t0 = Get-Date; $nextTurn = 2; $k = 0; $nextStall = 5; $lastFrame = @{}; $stallN = @{ $hostId = 0; $guestId = 0 }
while (((Get-Date) - $t0).TotalSeconds -lt $SoakSec) {
  $s = ((Get-Date) - $t0).TotalSeconds
  if ($s -ge $nextStall) {
    $nextStall = $s + 10
    foreach ($id in $hostId, $guestId) {
      $fm = [regex]::Match("$(& py -3.14 $pilotPy --pid $id status 2>&1)", 'frame=(\d+)')
      $fr = if ($fm.Success) { [long]$fm.Groups[1].Value } else { -1 }
      if ($fr -ge 0 -and $fr -eq $lastFrame[$id]) { $stallN[$id] = 1 + $stallN[$id] } else { $stallN[$id] = 0 }
      $lastFrame[$id] = $fr
      if ($stallN[$id] -ge 2) { "  S+$([int]$s) s: $(if ($id -eq $hostId) { 'host' } else { 'guest' }) stalled (frame $fr for 20 s): B"; Focus $id; & py -3.14 $pilotPy --pid $id tap B --sec 0.15 2>&1 | Out-Null; $stallN[$id] = 0 }
    }
  }
  if ($s -ge $nextTurn) {
    ++$k; $nextTurn += 10
    $me = if (($k % 2) -eq 1) { $hostId } else { $guestId }; $ot = if ($me -eq $hostId) { $guestId } else { $hostId }
    $d = FollowStep $me $ot
    if ($k % 6 -lt 2) { "  S+$([int]$s) s: follow $(if ($me -eq $hostId) { 'host' } else { 'guest' }) dist $([int]$d) m" }
  }
  Start-Sleep 1
}
"phase P at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
# P (not measured): up to 60 s to close within 200 m (the guest steers), then the frames
for ($i = 0; $i -lt 6; ++$i) { $d = FollowStep $guestId $hostId; "  P: guest follow dist $([int]$d) m"; if ($d -ge 0 -and $d -le 200) { break }; Start-Sleep 6 }
Frame $hostId 'host_own'
for ($i = 0; $i -lt 4; ++$i) { Frame $guestId "guest_P$i"; Focus $guestId; Stick $guestId -1 0 3; Start-Sleep 5 }
"appearance_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "appearance_rig done"

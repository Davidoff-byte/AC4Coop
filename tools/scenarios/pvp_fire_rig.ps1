# S-pvp-fire choreography (beside S-link; written 2026-12-06 before its first run). The Havana boot save.
#   0  both copies to sea (sea_route, as board_real_rig / sea_aboard_rig), W 60 s
#   S  "phase S" (-SoakSec s): every 4 s the host's Jackdaw is teleported (pilot teleport --ship, yaw kept) -SideM m beside
#      the guest's Jackdaw, the guest's ship on the host's left (the host's facing row1 turned +90 deg), and every -FlipSec s
#      on its right, so both of the host's broadsides get a target; both copies fire their own broadsides by
#      Dev.ShipFireTestSec (sides 0-3 in turn). A frame of each copy every -FlipSec s.
#   F  "phase F", end
# Prints "phase W|S|F at ... guestLogLine N hostLogLine M", "place <k> side L|R ...".
param([Parameter(Mandatory)][string]$Repo, [string]$FrameDir = $(Join-Path $env:TEMP 'spvpfire_frames'), [double]$SideM = 45,
      [int]$SoakSec = 240, [int]$FlipSec = 24)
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
if ($ps.Count -ne 2) { "pvp_fire_rig: no two copies in the world"; Set-Content $stopFile "pvp_fire_rig: no two copies"; return }
Start-Sleep 15
$hostId = $ps[0].Id; $guestId = $ps[1].Id
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function Reloads($id) { @(Select-String -Path (Join-Path $gd "phase1_log_$id.txt") -SimpleMatch 'world was reloaded').Count }
function Focus($id) { try { [Microsoft.VisualBasic.Interaction]::AppActivate($id) } catch {} }
function Stick($id, $x, $y, $sec) { & py -3.14 $pilotPy --pid $id stick $x $y --sec $sec 2>&1 | Out-Null }
function Frame($id, $name) { & py -3.14 $pilotPy --pid $id frame --out (Join-Path $FrameDir "$name.png") 2>&1 | Out-Null }
# -Follow: a ship's position and heading: the heading from its motion since its last sample (when it moved > 10 m),
# else the player's matrix row 1 (the facing; at the helm it faces the bow, UNVERIFIED)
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
"pvp_fire_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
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
"phase W at $(Get-Date -Format HH:mm:ss)"; Start-Sleep 60
function P { & py -3.14 $pilotPy @args 2>&1 }
function Nav($id) {
  $m = [regex]::Match("$(P --pid $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)\s+row0=\([-\d.]+,[-\d.]+,[-\d.]+\) row1=\(([-\d.]+),([-\d.]+),[-\d.]+\)')
  if (-not $m.Success) { return $null }
  $hx = [double]$m.Groups[4].Value; $hy = [double]$m.Groups[5].Value; $hl = [math]::Sqrt($hx * $hx + $hy * $hy)
  if ($hl -lt 0.1) { return $null }
  [pscustomobject]@{ X = [double]$m.Groups[1].Value; Y = [double]$m.Groups[2].Value; Hx = $hx / $hl; Hy = $hy / $hl }
}
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
$t0 = Get-Date; $k = 0; $lastFrame = -1
while (((Get-Date) - $t0).TotalSeconds -lt $SoakSec) {
  $el = ((Get-Date) - $t0).TotalSeconds
  $side = if ([math]::Floor($el / $FlipSec) % 2 -eq 0) { 1 } else { -1 }   # 1: the guest on the host's left
  $h = Nav $hostId; $g = Nav $guestId
  if ($h -and $g) {
    $lx = -$h.Hy; $ly = $h.Hx                                              # the host's left (z up)
    $tx = $g.X - $side * $SideM * $lx; $ty = $g.Y - $side * $SideM * $ly
    $r = P --pid $hostId teleport ([math]::Round($tx, 2)) ([math]::Round($ty, 2)) 0 --ship | Select-Object -First 1
    ++$k; if ($k % 5 -eq 1) { "place $k side $(if ($side -eq 1) { 'L' } else { 'R' }) host ship to ($([math]::Round($tx,1)), $([math]::Round($ty,1))) guest at ($($g.X), $($g.Y)): $r" }
  }
  $fi = [math]::Floor($el / $FlipSec)
  if ($fi -ne $lastFrame) { $lastFrame = $fi; Frame $hostId "host_$fi"; Frame $guestId "guest_$fi" }
  Start-Sleep 4
}
"phase F at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
"pvp_fire_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "pvp_fire_rig done"

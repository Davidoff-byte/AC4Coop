# S-board-real choreography (beside S-link). Written 2026-12-06, before its first run.
#   0  both copies to the sea point north of Havana (sea_route), as sea_aboard_rig
#   W  the guest's dev test hits cripple one boardable host ship (S-link keys: Dev.NavalTestHitSec / Pct / BoardTestSec);
#      wait up to -CripWaitSec s for a host "[Board] host ship <id> state .. -> <st>" with the crippled bit (8)
#   amendment 1 (after run 1, before run 2): phase P makes up to 6 approaches (newest track position, -SideM = 12 m west,
#      B held 1.5 s to stop, 4 s, B 0.2 s, 8 s watching for Boarded); X / Y presses dropped
#   P  "phase P": the host's Jackdaw is teleported -SideM m beside the crippled ship (its last host track position, offset
#      west), frame; the host taps B 0.2 s (the boarding prompt, UNVERIFIED which button); if no Boarded bit (16) shows on
#      that ship within 8 s, it holds B 1.5 s, then taps X, then Y (8 s each), frames after each
#   S  "phase S": -ObserveSec s, no inputs; F: end
# Prints "crippled <id> ...", "phase P|S|F at ... guestLogLine N hostLogLine M", "press <btn>: boarded yes|no".
param([Parameter(Mandatory)][string]$Repo, [string]$FrameDir = $(Join-Path $env:TEMP 'sboardreal_frames'), [int]$CripWaitSec = 420,
      [double]$SideM = 12, [int]$ObserveSec = 120, [int]$CaptureSec = 0)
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
if ($ps.Count -ne 2) { "board_real_rig: no two copies in the world"; Set-Content $stopFile "board_real_rig: no two copies"; return }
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
"board_real_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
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
$hostLog = Join-Path $gd "phase1_log_$hostId.txt"
function P { & py -3.14 $pilotPy @args 2>&1 }
function ShipState([string]$id) {
  $l = Select-String -Path $hostLog -Pattern "\[Board\] host ship $id state [0-9A-F]{2} -> ([0-9A-F]{2})" | Select-Object -Last 1
  if ($l) { [Convert]::ToInt32($l.Matches[0].Groups[1].Value, 16) } else { -1 }
}
"phase W at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
$t0 = Get-Date; $crip = $null
while (((Get-Date) - $t0).TotalSeconds -lt $CripWaitSec) {
  $c = Select-String -Path $hostLog -Pattern '\[Board\] host ship ([0-9A-F]{8}) state [0-9A-F]{2} -> ([0-9A-F]{2})' | Where-Object {
    ([Convert]::ToInt32($_.Matches[0].Groups[2].Value, 16) -band 8) -and -not ([Convert]::ToInt32($_.Matches[0].Groups[2].Value, 16) -band 6) } | Select-Object -Last 1
  if ($c) { $crip = $c.Matches[0].Groups[1].Value; break }
  Start-Sleep 5
}
if (-not $crip) { "no crippled host ship in $CripWaitSec s"; "phase F at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"; Set-Content $stopFile "board_real_rig: no cripple"; return }
$tr = Select-String -Path $hostLog -Pattern "\[Ship\] track $crip host pos ([-\d.]+) ([-\d.]+) ([-\d.]+)" | Select-Object -Last 1
"crippled $crip state $(ShipState $crip) at $(Get-Date -Format HH:mm:ss) pos $(if ($tr) { "$($tr.Matches[0].Groups[1].Value) $($tr.Matches[0].Groups[2].Value)" } else { '?' })"
if (-not $tr) { "no track position for $crip"; Set-Content $stopFile "board_real_rig: no position"; return }
$sx = [double]$tr.Matches[0].Groups[1].Value; $sy = [double]$tr.Matches[0].Groups[2].Value
"phase P at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Focus $hostId; Start-Sleep 1
# amendment 1 (2026-12-06, after run 1, before run 2; infrastructure, R0-R3 unchanged): run 1 teleported once to a 17 s old
# track position 22 m off and its B taps landed while the Jackdaw still sailed (B at the wheel is "stop"; the board hint
# stayed greyed, the crippled ship 60-80 m ahead in the frames). Now up to 6 approaches: the crippled ship's newest track
# position, the host ship -SideM m west of it, B held 1.5 s (stop), 4 s, frame, B 0.2 s, 8 s watching for Boarded.
$boarded = $false
foreach ($a in 1..6) {
  $tr = Select-String -Path $hostLog -Pattern "\[Ship\] track $crip host pos ([-\d.]+) ([-\d.]+) ([-\d.]+)" | Select-Object -Last 1
  $sx = [double]$tr.Matches[0].Groups[1].Value; $sy = [double]$tr.Matches[0].Groups[2].Value
  "  approach ${a}: host ship to ($($sx - $SideM), $sy): $(P --pid $hostId teleport ($sx - $SideM) $sy 0 --ship | Select-Object -First 1)"
  P --pid $hostId tap B --sec 1.5 | Out-Null; Start-Sleep 4
  Frame $hostId "p_approach_$a"
  P --pid $hostId tap B --sec 0.2 | Out-Null
  $tb = Get-Date
  while (((Get-Date) - $tb).TotalSeconds -lt 8) { if ((ShipState $crip) -band 16) { $boarded = $true; break }; Start-Sleep 1 }
  "press B (approach $a): boarded $(if ($boarded) { 'yes' } else { 'no' }) (state $(ShipState $crip)) at $(Get-Date -Format HH:mm:ss)"
  Frame $hostId "p_after_$a"
  if ($boarded -or ((ShipState $crip) -band 6)) { break }
}
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
if ($boarded -and $CaptureSec -gt 0) {
  # -CaptureSec (S-capture, 2026-12-07): finish the boarding on the host. Every 3 s, every fighter (kind 2/3, not a player)
  # within 30 m of the host's player gets pilot lifehit 100000 (CSrvNPCHealth::SetLife to 0 from the player's frame); the
  # host taps A every 9 s (the capture's prompts). Stops when the ship leaves the boarded state or after -CaptureSec.
  $tc = Get-Date; $killed = @{}; $n = 0
  while (((Get-Date) - $tc).TotalSeconds -lt $CaptureSec) {
    if (Test-Path $stopFile) { break }
    $rows = @(P --pid $hostId scan --r 30 | ForEach-Object {
      $m = [regex]::Match($_, 'ent=([0-9A-F]{8}) kind=(\d) role=(\d+).*fighter=(\w+)'); if ($m.Success -and $_ -notmatch '<PLAYER>') { $m } })
    foreach ($m in $rows) {
      $e = $m.Groups[1].Value
      if ([int]$m.Groups[2].Value -in 2, 3 -and -not $killed[$e]) { $r = "$(P --pid $hostId lifehit $e 100000 | Select-Object -Last 1)"; "  kill $e role $($m.Groups[3].Value): $r"; if ($r -match 'after (-?\d+)' -and [int]$Matches[1] -le 0) { $killed[$e] = $true } }
    }
    if ((++$n % 3) -eq 0) { P --pid $hostId tap A --sec 0.15 | Out-Null }
    $st = ShipState $crip
    if (-not ($st -band 16)) { "capture: ship $crip state $st at $(Get-Date -Format HH:mm:ss), $($killed.Count) killed"; break }
    Start-Sleep 3
  }
  "capture end at $(Get-Date -Format HH:mm:ss): state $(ShipState $crip), $($killed.Count) killed"
  foreach ($k in 1..4) { Frame $hostId "c_menu_$k"; P --pid $hostId tap A --sec 0.15 | Out-Null; Start-Sleep 4 }
}
Start-Sleep $ObserveSec
Frame $hostId 's_end_host'; Frame $guestId 's_end_guest'
"phase F at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
"board_real_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "board_real_rig done"

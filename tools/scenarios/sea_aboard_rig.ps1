# S-sea-aboard choreography (phase 4b-2, beside S-link). Written 2026-11-30, before its first run:
#   0  both copies fast travel to the sea point north of Havana (tools\sea_route.ps1, OCR-steered; up to 2 retries each)
#   W  60 s: each copy builds its Jackdaw for the other's stream
#   S  600 s measured, both players at their own helm the whole time:
#        host: more sail at 0 s and 120 s, less sail at 300 s, more at 330 s, less at 480 s and 500 s; left 4 s every 30 s
#        guest: more sail at 200 s, less sail at 260 s
#        (amendment 3, before run 3: more sail = tap A, the "speed up" prompt at the wheel; less sail = tap B 0.15 s, a
#        hold of B releases the wheel. Runs 1-2 pushed the left stick, which moved neither ship: both drifted ~1 m/s.
#        The host turns left only, so it circles near the start instead of sailing off)
#        (amendment 4, before run 4: no frame captures in S - run 3's at 420 s froze the guest's game 17 s; the host
#        holds left 8 s of every 10 s, so it circles near the start: in run 3 it sailed 2.5 km off)
#   F  fast travels while each copy drives its ghost: F1 the guest, F2 the host, F3 the guest (the same map route, which
#      reloads the world), 55 s apart; per travel: confirmed, the traveller's world reloads before -> after, both alive
#   E  60 s after F3 (both rebuild their ghost)
# Prints "at sea host|guest: yes|no", "phase S|F|E at ... guestLogLine N hostLogLine M", "ft<k> <who>: ...".
# -Pvp (S-sea-pvp): S has no inputs at all - both stay at their helms, no sail change, no turn; the mod's test hits act.
param([Parameter(Mandatory)][string]$Repo, [string]$FrameDir = $(Join-Path $env:TEMP 'sseaaboard_frames'), [int]$SoakSec = 600, [switch]$Far, [switch]$Pvp, [int]$EWaitSec = 5, [switch]$GuestTurns, [int]$RegroupSec = 0, [switch]$Follow, [switch]$RegroupFar)
# -RegroupFar (S-crewdeck amendment 3): with -Follow, while the ships are over 300 m apart the guest takes the regroup
#   action (DevTools pilot `regroup` = RegroupKey's own action; S-regroup-sea run 3 PASS: 80 m beside), at most every 60 s
# -Follow (S-sea-defaults amendment 6): instead of the fixed turns, every 10 s one ship (alternating) steers toward the
# other when they are over 200 m apart (left / right 1-8 s by the bearing error), else circles left 4 s
# -RegroupSec N (S-sea-defaults amendment 5): every N s of S the guest fast-travels back to the sea point (sea_route)
# -GuestTurns (S-sea-defaults amendment 4): the turns alternate, host then guest, so both ships circle near the start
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
if ($ps.Count -ne 2) { "sea_aboard_rig: no two copies in the world"; Set-Content $stopFile "sea_aboard_rig: no two copies"; return }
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
"sea_aboard_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in $hostId, $guestId) { Stick $id 0 0.3 0.4; Start-Sleep 1 }
try { Add-Type -AssemblyName Microsoft.VisualBasic; Focus $guestId } catch {}
Start-Sleep 2
$route = @(& (Join-Path $tools 'sea_route.ps1') $hostId $guestId 2>&1); $route | ForEach-Object { "  route: $_" }
$miss = @($route | Where-Object { $_ -match '^(\d+) NOT AT SEA' } | ForEach-Object { [int]([regex]::Match($_, '^(\d+)').Groups[1].Value) })
# S-crewdeck amendment 4 (2026-12-11): runs 5-6 left copies on the Havana dock after 3 route tries in a row (BACK did not
# open the map then; the same BACK opened it minutes later, cause UNVERIFIED). Up to 6 retries, 20 s apart from the third.
for ($try = 1; $try -le 6 -and $miss.Count; ++$try) {
  if ($try -ge 3) { Start-Sleep 20 }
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
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
# the S timeline: [second, who, action]
# S-sea-soak (SoakSec > 600) repeats this 600 s cycle; from the soak on there is no second "less" at 500 s: in runs 4
# and 6 that B at a standstill released the host's wheel (captain 0), and the next cycle's A would act off the wheel
$cycle = if ($SoakSec -gt 600) { @(@(0, 'host', 'more'), @(120, 'host', 'more'), @(200, 'guest', 'more'), @(260, 'guest', 'less'),
                                   @(300, 'host', 'less'), @(330, 'host', 'more'), @(480, 'host', 'less')) }
         else { @(@(0, 'host', 'more'), @(120, 'host', 'more'), @(200, 'guest', 'more'), @(260, 'guest', 'less'),
                  @(300, 'host', 'less'), @(330, 'host', 'more'), @(480, 'host', 'less'), @(500, 'host', 'less')) }
if ($Far) { $cycle = @(@(0, 'host', 'more'), @(15, 'host', 'more')) }   # S-sea-far: full sail, straight off
if ($Pvp) { $cycle = @() }
if ($Pvp -and $Follow) { $cycle = @(@(0, 'host', 'more'), @(5, 'guest', 'more')) }   # S-shipfire amendment 1: some sail, so the follow steering moves them
$events = @()
for ($c = 0; $c * 600 -lt $SoakSec; ++$c) { foreach ($e in $cycle) { $events += ,@(($e[0] + 600 * $c), $e[1], $e[2]) } }
$nextStallCheck = 5; $lastFrame = @{}; $stallN = @{ $hostId = 0; $guestId = 0 }
$nextFarRegroup = 0
$t0 = Get-Date; $done = @{}; $nextTurn = 2; $k = 0; $nextRegroup = if ($RegroupSec -gt 0) { $RegroupSec } else { [int]::MaxValue }
while (((Get-Date) - $t0).TotalSeconds -lt $SoakSec) {
  $s = ((Get-Date) - $t0).TotalSeconds
  foreach ($e in $events) {
    $key = "$($e[0])$($e[1])$($e[2])"
    if ($done[$key] -or $s -lt $e[0]) { continue }
    $done[$key] = $true
    $ids = if ($e[1] -eq 'host') { @($hostId) } elseif ($e[1] -eq 'guest') { @($guestId) } else { @($hostId, $guestId) }
    foreach ($id in $ids) {
      switch ($e[2]) {
        'more'  { Focus $id; & py -3.14 $pilotPy --pid $id tap A --sec 0.15 2>&1 | Out-Null }
        'less'  { Focus $id; & py -3.14 $pilotPy --pid $id tap B --sec 0.15 2>&1 | Out-Null }
        'frame' { Frame $id "$(if ($id -eq $hostId) { 'host' } else { 'guest' })_$($e[0])s" }
      }
    }
    "  S+$([int]$s) s: $($e[1]) $($e[2])"
  }
  if ($s -ge $nextRegroup -and $s + 120 -lt $SoakSec) {   # not in the last 2 min of S
    $nextRegroup += $RegroupSec
    Focus $guestId; Start-Sleep 1
    $rr = @(& (Join-Path $tools 'sea_route.ps1') $guestId 2>&1); $rr | ForEach-Object { "  regroup route: $_" }
    "  S+$([int]$s) s: guest regroup travel (world reloads now $(Reloads $guestId))"
    $nextTurn = ((Get-Date) - $t0).TotalSeconds + 2
  }
  if ($Follow -and $s -ge $nextStallCheck) {   # amendment 8 / S-shipfire amendment 2: a copy whose player frames stop gets B
    # S-ghostneutral amendment 3 / S-sea-defaults amendment 10 (2026-12-01): checked every 2 s, not 10 s (B after 2 s stopped,
    # not 20 s): runs failed L6 only on game menus this watchdog left open 20-30 s (S-ghostneutral runs 3-4, soak run 6)
    $nextStallCheck = $s + 2
    foreach ($id in $hostId, $guestId) {
      $fm = [regex]::Match("$(& py -3.14 $pilotPy --pid $id status 2>&1)", 'frame=(\d+)')
      $fr = if ($fm.Success) { [long]$fm.Groups[1].Value } else { -1 }
      if ($fr -ge 0 -and $fr -eq $lastFrame[$id]) { $stallN[$id] = 1 + $stallN[$id] } else { $stallN[$id] = 0 }
      $lastFrame[$id] = $fr
      if ($stallN[$id] -ge 1) {
        "  S+$([int]$s) s: $(if ($id -eq $hostId) { 'host' } else { 'guest' }) stalled (frame $fr for 2 s, a menu): B"
        Focus $id; & py -3.14 $pilotPy --pid $id tap B --sec 0.15 2>&1 | Out-Null
        $stallN[$id] = 0
      }
    }
  }
  if ($Follow -and $s -ge $nextTurn) {   # amendment 6: alternate ships; beyond 200 m steer toward the other, else circle left
    ++$k; $nextTurn += 10
    $me = if (($k % 2) -eq 1) { $hostId } else { $guestId }; $ot = if ($me -eq $hostId) { $guestId } else { $hostId }
    $a = ShipNav $me; $b = ShipNav $ot
    # S-sea-defaults amendment 12 (2026-12-05): keep off Havana's coast. Soak run 8: the host sailed south past the guest
    # into the harbour (y 2325 -> 2149), its hull fell 12000 -> 9674, and its world reloaded 1.7 km away (P1, N5). A ship
    # south of y 2350 (the sea point is at y ~2450, the coast's guards at ~2270) is steered north before any follow step.
    $south = @(@(@($me, $a), @($ot, $b)) | Where-Object { $_[1] -and $_[1].Y -lt 2350 })
    if ($south.Count) {
      foreach ($sv in $south) {
        $sh = $sv[1]; $ang = [math]::Atan2($sh.Hx * 1 - $sh.Hy * 0, $sh.Hx * 0 + $sh.Hy * 1) * 180 / [math]::PI   # + = north is to the left
        $who = if ($sv[0] -eq $hostId) { 'host' } else { 'guest' }
        if ([math]::Abs($ang) -gt 15) {
          $sec = [math]::Round([math]::Min(8, 1 + [math]::Abs($ang) / 30), 1)
          Focus $sv[0]; Stick $sv[0] $(if ($ang -gt 0) { -1 } else { 1 }) 0 $sec
          "  S+$([int]$s) s: $who south of y 2350 (y $([int]$sh.Y)): steer $(if ($ang -gt 0) { 'left' } else { 'right' }) $sec s to the north"
        } else { "  S+$([int]$s) s: $who south of y 2350 (y $([int]$sh.Y)): heading north, hold" }
      }
    } elseif ($a -and $b) {
      $dx = $b.X - $a.X; $dy = $b.Y - $a.Y; $dist = [math]::Sqrt($dx * $dx + $dy * $dy)
      if ($RegroupFar -and $dist -gt 300 -and $s -ge $nextFarRegroup) {
        $nextFarRegroup = $s + 60
        $rg = @(& py -3.14 $pilotPy --pid $guestId regroup 2>&1) | Select-Object -Last 1
        "  S+$([int]$s) s: dist $([int]$dist) m: guest regroup ($rg)"
      }
      if ($dist -gt 200) {
        $ang = [math]::Atan2($a.Hx * $dy - $a.Hy * $dx, $a.Hx * $dx + $a.Hy * $dy) * 180 / [math]::PI   # + = the other is to the left
        if ([math]::Abs($ang) -gt 15) {
          $sec = [math]::Round([math]::Min(8, 1 + [math]::Abs($ang) / 30), 1)
          Focus $me; Stick $me $(if ($ang -gt 0) { -1 } else { 1 }) 0 $sec
          $followLog = "steer $(if ($ang -gt 0) { 'left' } else { 'right' }) $sec s"
        } else { $followLog = 'hold' }
      } else { Focus $me; Stick $me -1 0 4; $followLog = 'circle left 4 s' }
      if ($k % 6 -lt 2) { "  S+$([int]$s) s: follow $(if ($me -eq $hostId) { 'host' } else { 'guest' }) dist $([int]$dist) m heading $($a.Src): $followLog" }
    }
  } elseif (-not $Far -and -not $Pvp -and $s -ge $nextTurn) {
    ++$k; $nextTurn += 10
    if ($GuestTurns -and ($k % 2) -eq 0) { Focus $guestId; Stick $guestId -1 0 8 } else { Focus $hostId; Stick $hostId -1 0 8 }
  }
  Start-Sleep 1
}
"phase F at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
$n = 0
# (an if-expression's output unrolls a one-element array: far probes 2-3 ran their ft1 with junk ids - build the list instead)
$fts = @(@('guest', $guestId), @('host', $hostId), @('guest', $guestId))
if ($Far) { $fts = ,($fts[0]) }
foreach ($who in $fts) {
  ++$n
  $before = Reloads $who[1]
  Focus $who[1]; Start-Sleep 1
  $r = @(& (Join-Path $tools 'sea_route.ps1') $who[1] 2>&1); $r | ForEach-Object { "  route: $_" }
  Start-Sleep 55
  $travelled = [bool]($r | Where-Object { $_ -match 'cursor \d+ on target' }) -and -not ($r | Where-Object { $_ -match 'still open after the confirm|never on' })
  # S-sea-defaults amendment 11 (2026-12-05): one retry when the route failed and the world did not reload (soak run 7's
  # ft2: the host's frames stopped for ~2 min, so the map check saw nothing); B first closes a map or menu left open
  if (-not $travelled -and (Reloads $who[1]) -eq $before) {
    "  ft$n retry: the route did not travel (world reloads unchanged); B, 10 s, again"
    Focus $who[1]; & py -3.14 $pilotPy --pid $who[1] tap B --sec 0.15 2>&1 | Out-Null; Start-Sleep 10
    $r = @(& (Join-Path $tools 'sea_route.ps1') $who[1] 2>&1); $r | ForEach-Object { "  route (retry): $_" }
    Start-Sleep 55
    $travelled = [bool]($r | Where-Object { $_ -match 'cursor \d+ on target' }) -and -not ($r | Where-Object { $_ -match 'still open after the confirm|never on' })
  }
  $alive = [bool](Get-Process -Id $hostId -ErrorAction SilentlyContinue) -and [bool](Get-Process -Id $guestId -ErrorAction SilentlyContinue)
  "ft$n $($who[0]): fast travel confirmed $travelled, world reloads $before -> $(Reloads $who[1]), both alive $alive at $(Get-Date -Format HH:mm:ss)"
  if (-not $alive) { break }
}
Start-Sleep $EWaitSec   # S-sea-defaults: 120 (each copy needs a live AI ship spec to rebuild its ghost after a travel)
"phase E at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Start-Sleep 3
"sea_aboard_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "sea_aboard_rig done"

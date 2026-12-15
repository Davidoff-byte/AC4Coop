# S-fortcapture-owner choreography (beside S-link, the owner's own save). Written 2026-12-06, before its first run;
# amendment 1 (after run 1, before run 2) adds the war room and the Commander.
# The owner's save is mid-capture of the naval fort at about (-4030, 4045): its defences are down (no FortTowerManager in
# the world on either copy) and the HUD reads "kill the fort's officers 0/1"; both Jackdaws start at their wheels ~400 m
# west of it. Mapped live 2026-12-06 (recon session, play73): the officer is one of three Templars at ~(-4000, 4022, 27.6);
# then "reach the war room": the war room's door prompt "open door" (B) shows inside at (-3996.5, 4047.5, 34.9); then
# "kill the fort's Commander" (in the room); his death plays the capture (cinematic, autosave, world map), after which a
# new FortTowerManager is in the world, friendly 1, destroyed 0.
#   0  wait until both copies are in the world, then 45 s
#   0a amendment 3 (2026-12-06, after run 3, before run 4; infrastructure, no check changed): run 3's host Jackdaw had
#      drifted to (-4040, 4124) before K, so the whole yard sat inside the crew exclusion and K killed 0. Each Jackdaw that
#      is more than 80 m from its save spot (host -HostShipX/-HostShipY, guest -GuestShipX/-GuestShipY: runs 1-2's starts)
#      is teleported back (pilot teleport --ship), 8 s, and the start spots are read after that
#   K  "phase K": the host leaves its wheel (B 0.15 s, 6 s, B 0.15 s, 4 s, B held 1.5 s), Edward teleported to the yard
#      (-YardX, -YardY, -YardZ); rounds r = 60 and 100 m, 12 s apart: every character within r of Edward that is not a
#      player and is more than -CrewM m from both Jackdaws' start spots is given pilot lifehit <ent> 100000
#   R  "phase R" (amendment 1): Edward teleported to the war room door (-DoorX, -DoorY, -DoorZ), B tapped 0.2 s, 6 s; then
#      every character within 20 m is given lifehit (the Commander); 25 s; B tapped (closes the world map the capture
#      opens), 15 s
#      amendment 5: the door's B tap repeats (6 s apart, at most 5) until a character is within 20 m
#      amendment 4: after the 25 s, wait up to 40 s for the host's tick to stop (the capture's world map), then tap B
#      every 6 s (at most 8) until the tick runs again; 10 s
#   S  "phase S": -ObserveSec s, no inputs; F: end
# Prints "phase K|R|S|F at ... guestLogLine N hostLogLine M", "kill <ent> ...", frames %TEMP%\sfortowner_*.png.
param([Parameter(Mandatory)][string]$Repo, [Parameter(Mandatory)][string]$LockTag,
      [double]$YardX = -4039, [double]$YardY = 4055, [double]$YardZ = 13.2, [double]$DoorX = -3996.5, [double]$DoorY = 4047.5, [double]$DoorZ = 35.5,
      [double]$CrewM = 150, [int]$ObserveSec = 150,
      [double]$HostShipX = -4362, [double]$HostShipY = 4000, [double]$GuestShipX = -4540, [double]$GuestShipY = 4065)
$tools = Join-Path $Repo 'tools'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'
$pilotPy = Join-Path $tools 'pilot.py'
$deadline = (Get-Date).AddMinutes(8)
$ps = @()
while ((Get-Date) -lt $deadline) {
  $ps = @(Get-Process AC4BFSP -ErrorAction SilentlyContinue | Sort-Object StartTime)
  $own = $LockTag -and (Test-Path 'D:\AC4-RE\rig.lock') -and ("$(Get-Content 'D:\AC4-RE\rig.lock' -ErrorAction SilentlyContinue)" -like "*$LockTag*")
  if ($ps.Count -eq 2 -and $own) {
    $inw = @($ps | Where-Object { $l = Join-Path $gd "phase1_log_$($_.Id).txt"; (Test-Path $l) -and (Select-String -Path $l -SimpleMatch '[Tick] in world' -Quiet) })
    if ($inw.Count -eq 2) { break }
  }
  Start-Sleep 3
}
if ($ps.Count -ne 2 -or -not $own) { "fortcapture_owner_rig: no two copies of our run in the world"; if ($own) { Set-Content $stopFile "fortcapture_owner_rig: no world" }; return }
Start-Sleep 45
$hostId = $ps[0].Id; $guestId = $ps[1].Id
$hostLog = Join-Path $gd "phase1_log_$hostId.txt"
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function Focus($id) { try { [Microsoft.VisualBasic.Interaction]::AppActivate($id) } catch {} }
function P { & py -3.14 $pilotPy @args 2>&1 }
function Pos($id) {
  $m = [regex]::Match("$(P --pid $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value, [double]$m.Groups[3].Value) } else { $null }
}
try { Add-Type -AssemblyName Microsoft.VisualBasic } catch {}
"fortcapture_owner_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($r in @(@('host', $hostId, $HostShipX, $HostShipY), @('guest', $guestId, $GuestShipX, $GuestShipY))) {
  $q = Pos $r[1]
  if ($q -and [math]::Sqrt([math]::Pow($q[0] - $r[2], 2) + [math]::Pow($q[1] - $r[3], 2)) -gt 80) {
    "  $($r[0]) at ($($q -join ', ')) drifted from its save spot: ship back to ($($r[2]), $($r[3])): $(P --pid $r[1] teleport $r[2] $r[3] 0 --ship | Select-Object -First 1)"
    Start-Sleep 8
  }
}
$hs = Pos $hostId; $gs = Pos $guestId
"start host pos=($($hs -join ', ')) guest pos=($($gs -join ', '))"
"phase K at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Focus $hostId; Start-Sleep 1
P --pid $hostId tap B --sec 0.15 | Out-Null; Start-Sleep 6
P --pid $hostId tap B --sec 0.15 | Out-Null; Start-Sleep 4
P --pid $hostId tap B --sec 1.5 | Out-Null; Start-Sleep 3
$reloads0 = @(Select-String -Path $hostLog -SimpleMatch '[Tick] left world').Count
"  Edward to ($YardX, $YardY, $YardZ): $(P --pid $hostId teleport $YardX $YardY $YardZ | Select-Object -Last 1)"
Start-Sleep 5
$p = Pos $hostId
"ashore: host pos=($($p -join ', '))"
$ok = $p -and [math]::Sqrt([math]::Pow($p[0] - $YardX, 2) + [math]::Pow($p[1] - $YardY, 2)) -lt 30
if (-not $ok) { "  Edward is not on the yard: no kills" }
$killed = @{}
foreach ($r in 60, 100) {
  if (-not $ok) { break }
  if (@(Select-String -Path $hostLog -SimpleMatch '[Tick] left world').Count -ne $reloads0) { "  the host's world reloaded: no more kills"; break }
  $scan = @(P --pid $hostId scan --r $r)
  "  round r=${r}: $($scan | Select-Object -First 1)"
  foreach ($line in $scan) {
    $m = [regex]::Match($line, '^\s*([\d.]+) m\s+ent=([0-9A-F]{8}) kind=(\d) role=(\d+)\((\w+)\).*pos=\(([-\d.]+),([-\d.]+),([-\d.]+)\)')
    if (-not $m.Success -or $line -match '<PLAYER>' -or $killed.ContainsKey($m.Groups[2].Value)) { continue }
    $x = [double]$m.Groups[6].Value; $y = [double]$m.Groups[7].Value
    $crew = $false
    foreach ($s in @($hs, $gs)) { if ($s -and [math]::Sqrt([math]::Pow($x - $s[0], 2) + [math]::Pow($y - $s[1], 2)) -lt $CrewM) { $crew = $true } }
    if ($crew) { continue }
    $killed[$m.Groups[2].Value] = 1
    "  kill $($m.Groups[2].Value) at $($m.Groups[1].Value) m kind $($m.Groups[3].Value) role $($m.Groups[5].Value) pos ($x, $y): $(P --pid $hostId lifehit $($m.Groups[2].Value) 100000 | Select-Object -Last 1)"
  }
  Start-Sleep 12
}
"kills $($killed.Count)"
"phase R at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
if ($ok -and @(Select-String -Path $hostLog -SimpleMatch '[Tick] left world').Count -eq $reloads0) {
  Focus $hostId
  "  Edward to the war room door ($DoorX, $DoorY, $DoorZ): $(P --pid $hostId teleport $DoorX $DoorY $DoorZ | Select-Object -Last 1)"
  Start-Sleep 3
  P --pid $hostId frame --out (Join-Path $env:TEMP 'sfortowner_door.png') | Out-Null
  # amendment 5 (after run 5, before run 6; infrastructure): run 5's one B tap at the door opened nothing (HUD still
  # "reach the war room", 0 characters within 20 m; run 4: 11). B 0.2 s, 6 s, scan r 20, up to 5 times until the scan
  # shows a character that is not a player.
  $room = @()
  foreach ($i in 1..5) {
    Focus $hostId; P --pid $hostId tap B --sec 0.2 | Out-Null; Start-Sleep 6
    $room = @(P --pid $hostId scan --r 20 | Where-Object { $_ -match 'ent=[0-9A-F]{8}' -and $_ -notmatch '<PLAYER>' })
    "  door B tap ${i}: $($room.Count) characters within 20 m"
    if ($room.Count) { break }
  }
  P --pid $hostId frame --out (Join-Path $env:TEMP 'sfortowner_room.png') | Out-Null
  foreach ($line in $room) {
    $m = [regex]::Match($line, '^\s*([\d.]+) m\s+ent=([0-9A-F]{8}) kind=(\d) role=(\d+)\((\w+)\)')
    if (-not $m.Success -or $line -match '<PLAYER>' -or $killed.ContainsKey($m.Groups[2].Value)) { continue }
    $killed[$m.Groups[2].Value] = 1
    "  kill (room) $($m.Groups[2].Value) at $($m.Groups[1].Value) m role $($m.Groups[5].Value): $(P --pid $hostId lifehit $m.Groups[2].Value 100000 | Select-Object -Last 1)"
  }
  Start-Sleep 25
  P --pid $hostId frame --out (Join-Path $env:TEMP 'sfortowner_after.png') | Out-Null
  # amendment 4 (after run 4, before run 5; infrastructure): run 4's one B tap came ~2 s before the capture's world map
  # opened, so the host sat on the map to the end (the mod's tick does not run under it: no census, no send). Wait up to
  # 40 s for the tick to stop (the map), then tap B every 6 s (at most 8) until it runs again.
  function TickRuns { $a = @(Select-String -Path $hostLog -SimpleMatch '[Pose] self').Count; Start-Sleep 4; @(Select-String -Path $hostLog -SimpleMatch '[Pose] self').Count -gt $a }
  $mapAt = $null
  foreach ($i in 1..10) { if (-not (TickRuns)) { $mapAt = Get-Date -Format HH:mm:ss; break } }
  "  host tick stopped (the map) at $mapAt"
  if ($mapAt) {
    foreach ($i in 1..8) { Focus $hostId; P --pid $hostId tap B --sec 0.2 | Out-Null; Start-Sleep 2; if (TickRuns) { "  host tick runs again after B tap $i"; break } }
  }
  Start-Sleep 10
}
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Start-Sleep $ObserveSec
"phase F at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) { "end $($r[0]) pos=($((Pos $r[1]) -join ', '))" }
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) { P --pid $r[1] frame --out (Join-Path $env:TEMP "sfortowner_$($r[0]).png") | Out-Null }
Start-Sleep 3
"fortcapture_owner_rig done at $(Get-Date -Format HH:mm:ss)"
if (("$(Get-Content 'D:\AC4-RE\rig.lock' -ErrorAction SilentlyContinue)" -like "*$LockTag*")) { Set-Content $stopFile "fortcapture_owner_rig done" }

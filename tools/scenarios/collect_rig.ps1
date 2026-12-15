# S-collect choreography (beside S-link). Written 2026-12-07, before its first run.
#   W  both copies in the world; wait for the host's first "[Collect] census" lines (the probe runs on both)
#   C  for each chest of the host's census within -NearM (nearest first, at most -Tries): the guest is teleported -GuestM m
#      east of it, then the host 1.0 m west of it (yaw toward it); frame; host taps B 0.2 s, 5 s; if the host's log has no
#      "[Collect] fire chest ... id <that id> ... (ItemCollected)" line, it holds B 1.2 s, 5 s, then taps X 0.2 s, 5 s.
#      The first chest that logs ItemCollected is "opened"; frames of both copies 3 s and 12 s after.
#   K  the same for one collectible of kind -Collectible (spawned by default): both teleported onto it (the host on it,
#      the guest -GuestM m east), 6 s, then the host taps B / holds B as above; "taken" = the host logs Collected /
#      ItemCollected for that id
#   S  -ObserveSec s, no inputs; F: end
# Prints "chest <id> at (x, y, z) d <m>: opened yes|no by <press>", "collectible <kind> <id> ...: taken yes|no by <press>",
# "phase X at ... hostLogLine N guestLogLine M".
param([Parameter(Mandatory)][string]$Repo, [string]$FrameDir = $(Join-Path $env:TEMP 'scollect_frames'), [double]$NearM = 400,
      [int]$Tries = 5, [double]$GuestM = 4, [double]$GuestKM = 30, [string]$Collectible = 'spawned', [int]$ObserveSec = 40)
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
if ($ps.Count -ne 2) { "collect_rig: no two copies in the world"; Set-Content $stopFile "collect_rig: no two copies"; return }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
$lh = Join-Path $gd "phase1_log_$hostId.txt"; $lg = Join-Path $gd "phase1_log_$guestId.txt"
function P { & py -3.14 $pilotPy @args 2>&1 }
function Frame($id, $name) { P --pid $id frame --out (Join-Path $FrameDir "$name.png") | Out-Null }
function Lines($f) { @(Get-Content $f).Count }
function Phase($x) { "phase $x at $(Get-Date -Format HH:mm:ss) hostLogLine $(Lines $lh) guestLogLine $(Lines $lg)" }
"collect_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in $hostId, $guestId) { P --pid $id stick 0 0.3 --sec 0.4 | Out-Null; Start-Sleep 1 }
# W: the host's census (the probe's first census is 20 s after the world; the near lines once per changed set)
$objs = @()
$cdl = (Get-Date).AddMinutes(3)
while ((Get-Date) -lt $cdl -and -not $objs.Count) {
  Start-Sleep 5
  $objs = @(Select-String -Path $lh -Pattern '\[Collect\] census concrete (\w+) ([0-9A-F]{8}) vt ([0-9A-F]{8}) id ([0-9A-F]{16}) .* pos \(([-\d.]+), ([-\d.]+), ([-\d.]+)\) d ([-\d.]+)' |
    ForEach-Object { $g = $_.Matches[0].Groups; [pscustomobject]@{ Kind = $g[1].Value; Ptr = $g[2].Value; Id = $g[4].Value; X = [double]$g[5].Value; Y = [double]$g[6].Value; Z = [double]$g[7].Value; D = [double]$g[8].Value } } |
    Where-Object { $_.D -ge 0 -and $_.D -le $NearM })
}
Phase 'W'
"census near: $($objs.Count) ($(@($objs | Group-Object Kind | ForEach-Object { "$($_.Name)=$($_.Count)" }) -join ' '))"
$uniq = @{}; $objs = @($objs | Where-Object { if ($uniq[$_.Id]) { $false } else { $uniq[$_.Id] = 1; $true } } | Sort-Object D)
# a census object is matched by its position key (id); a scan candidate (no entity of its own) by its owner pointer
function Fired($id, $from, $pat) { [bool](@(Get-Content $lh | Select-Object -Skip $from) | Where-Object { $_ -match "\[Collect\] fire \w+ (owner $id .*|.* id $id .*)\($pat\)" }) }
function TryTake($o, $tag, $pat, $onIt, $gm = $GuestM) {
  $hx = if ($onIt) { $o.X } else { $o.X - 1.0 }
  "  ${tag}: guest -> $(P --pid $guestId teleport ($o.X + $gm) $o.Y ($o.Z + 0.3) | Select-String 'RESULT' )"
  "  ${tag}: host  -> $(P --pid $hostId teleport $hx $o.Y ($o.Z + 0.3) --yaw 270 | Select-String 'RESULT' )"
  Start-Sleep 3
  Frame $hostId "${tag}_before_host"
  $from = Lines $lh
  if ($onIt) { Start-Sleep 6; if (Fired $o.Id $from $pat) { return 'walk' } }
  foreach ($press in @(@('B', 0.2), @('B', 1.2), @('X', 0.2))) {
    P --pid $hostId tap $press[0] --sec $press[1] | Out-Null
    Start-Sleep 5
    if (Fired $o.Id $from $pat) { return "$($press[0])$($press[1])" }
  }
  return ''
}
# C: a chest
Phase 'C'
$opened = $null
foreach ($o in @($objs | Where-Object Kind -eq 'chest' | Select-Object -First $Tries)) {
  if (Test-Path $stopFile) { break }
  # amended 2026-12-07 after run 7: TryTake's teleport report lines are pipeline output too, so $by was never empty and
  # every first try read "yes"; the result is the last line only
  $res = @(TryTake $o "chest_$($o.Id)" 'ItemCollected|Collected' $false); $res | Select-Object -SkipLast 1; $by = "$($res[-1])"
  "chest $($o.Id) at ($($o.X), $($o.Y), $($o.Z)) d $($o.D): opened $(if ($by) { "yes by $by" } else { 'no' })"
  if ($by) { $opened = $o; Start-Sleep 3; Frame $hostId 'chest_open_host'; Frame $guestId 'chest_open_guest'; Start-Sleep 9; Frame $hostId 'chest_late_host'; Frame $guestId 'chest_late_guest'; break }
}
# K: a collectible; with no entity of its own, the entities the census scan found for it (nearest first, owner as id)
Phase 'K'
$kc = @($objs | Where-Object Kind -eq $Collectible)
if (-not $kc.Count -and $Collectible -eq 'spawned') {
  # amended 2026-12-07 (fragments): a Spawned's spec point (frame 1 anchored or 3 world), at any distance, nearest first
  $kc = @(Select-String -Path $lh -Pattern '\[Collect\] spec spawned ([0-9A-F]{8}) frame [13] anchor vt [0-9A-F]{8} id ([0-9A-F]{16}) pos \(([-\d.]+), ([-\d.]+), ([-\d.]+)\) d ([-\d.]+)' |
    ForEach-Object { $g = $_.Matches[0].Groups; [pscustomobject]@{ Kind = 'spawned'; Ptr = $g[1].Value; Id = $g[2].Value; X = [double]$g[3].Value; Y = [double]$g[4].Value; Z = [double]$g[5].Value; D = [double]$g[6].Value } } |
    Where-Object { $_.D -ge 0 })
  $u3 = @{}; $kc = @($kc | Where-Object { if ($u3[$_.Id]) { $false } else { $u3[$_.Id] = 1; $true } } | Sort-Object D)
  "spec candidates spawned: $($kc.Count)$(@($kc | ForEach-Object { " $($_.Id)@($($_.X), $($_.Y), $($_.Z)) d $($_.D)" }) -join '')"
}
if (-not $kc.Count) {
  $kc = @(Select-String -Path $lh -Pattern "\[Collect\] scan $Collectible ([0-9A-F]{8}) (\S+) .*ent ([0-9A-F]{8}) pos \(([-\d.]+), ([-\d.]+), ([-\d.]+)\) d ([-\d.]+)" |
    ForEach-Object { $g = $_.Matches[0].Groups; [pscustomobject]@{ Kind = $Collectible; Ptr = $g[1].Value; Id = $g[1].Value; Via = $g[2].Value; X = [double]$g[4].Value; Y = [double]$g[5].Value; Z = [double]$g[6].Value; D = [double]$g[7].Value } } |
    Where-Object { $_.D -ge 0 -and $_.D -le $NearM })
  $u2 = @{}; $kc = @($kc | Where-Object { if ($u2[$_.Ptr]) { $false } else { $u2[$_.Ptr] = 1; $true } } | Sort-Object D)
  "scan candidates ${Collectible}: $($kc.Count)$(@($kc | ForEach-Object { " $($_.Ptr)@$($_.Via)" }) -join '')"
}
# amended 2026-12-08 (after run 8, before run 9): a Spawned's entity spawns only near a player (its outer must be live:
# outer chart trigger role 0x04E36330 seen), some seconds after arrival. TrySpawned puts the host on the spec point,
# waits up to 65 s for the host's own "spec spawned <ptr> ... ent <non-zero> entPos (...)" line, then teleports the host
# into the entity (feet 1.0 m below it) every 2 s, 8 times; the take is still judged from the log (Fired), as before.
function OuterOf($conc) {
  $m = Select-String -Path $lh -Pattern "\[Collect\] census collectable spawned ([0-9A-F]{8}) vt 02716B00 id \S+ concrete $conc" | Select-Object -First 1
  if ($m) { $m.Matches[0].Groups[1].Value } else { '' }
}
function LiveOuter($outer) {   # $null: unknown (no role line yet); else true when the outer got the 0x04E36330 trigger
  $r = Select-String -Path $lh -Pattern '\[Collect\] idx (\d+) globals \d+: 04E36330' | Select-Object -First 1
  if (-not $r -or -not $outer) { return $null }
  $ix = $r.Matches[0].Groups[1].Value
  [bool](Select-String -Path $lh -Pattern "\[Collect\] fire collectable owner $outer .* idx $ix " -Quiet)
}
function TrySpawned($o, $tag) {
  # amended 2026-12-08 after run 10: the guest's own entity must spawn (it spawns near a player), so the guest stands
  # 20 m off (outside any collection radius seen), the first of four directions whose teleport holds
  foreach ($dv in @(@(20, 0), @(0, 20), @(-20, 0), @(0, -20))) {
    $gr = "$(P --pid $guestId teleport ($o.X + $dv[0]) ($o.Y + $dv[1]) ($o.Z + 0.3) | Select-String 'RESULT')"
    "  ${tag}: guest ($($dv[0]), $($dv[1])) -> $gr"
    if ($gr -match 'held at the target') { break }
  }
  $from = Lines $lh
  "  ${tag}: host  -> $(P --pid $hostId teleport $o.X $o.Y ($o.Z + 0.3) --yaw 270 | Select-String 'RESULT' )"
  $outer = OuterOf $o.Ptr
  $pat = "ItemCollected|Collected"
  $isFired = { (Fired $o.Id $from $pat) -or ($outer -and (Fired $outer $from $pat)) }
  $t0 = Get-Date; $e = $null
  while (((Get-Date) - $t0).TotalSeconds -lt 65 -and -not $e) {
    Start-Sleep 3
    if (& $isFired) { return 'walk' }
    $e = @(Get-Content $lh | Select-Object -Skip $from | Select-String "\[Collect\] spec spawned $($o.Ptr) .* ent ([0-9A-F]{8}) entPos \(([-\d.]+), ([-\d.]+), ([-\d.]+)\)" |
      Where-Object { $_.Matches[0].Groups[1].Value -ne '00000000' }) | Select-Object -First 1
  }
  if (-not $e) { "  ${tag}: host's entity did not spawn in 65 s (outer $outer)"; return '' }
  $g = $e.Matches[0].Groups; $ex = [double]$g[2].Value; $ey = [double]$g[3].Value; $ez = [double]$g[4].Value
  "  ${tag}: host's entity $($g[1].Value) at ($ex, $ey, $ez) after $([int]((Get-Date) - $t0).TotalSeconds) s"
  Frame $hostId "${tag}_spawned_host"
  for ($k = 1; $k -le 8; $k++) {
    P --pid $hostId teleport $ex $ey ($ez - 1.0) --yaw 270 | Out-Null
    Start-Sleep 2
    if (& $isFired) { return "touch$k" }
  }
  foreach ($press in @(@('B', 0.2), @('X', 0.2))) {
    P --pid $hostId teleport $ex $ey ($ez - 1.0) --yaw 270 | Out-Null
    P --pid $hostId tap $press[0] --sec $press[1] | Out-Null
    Start-Sleep 4
    if (& $isFired) { return "$($press[0])$($press[1])" }
  }
  return ''
}
foreach ($o in @($kc | Select-Object -First $Tries)) {
  if (Test-Path $stopFile) { break }
  if ($Collectible -eq 'spawned' -and $o.Ptr) {
    $live = LiveOuter (OuterOf $o.Ptr)
    if ($live -eq $false) { "collectible spawned $($o.Id): outer $(OuterOf $o.Ptr) not live (no 0x04E36330 trigger), skipped"; continue }
    $res = @(TrySpawned $o "coll_$($o.Id)"); $res | Select-Object -SkipLast 1; $by = "$($res[-1])"
    "collectible $Collectible $($o.Id) at ($($o.X), $($o.Y), $($o.Z)) d $($o.D): taken $(if ($by) { "yes by $by" } else { 'no' })"
    if ($by) { Start-Sleep 3; Frame $hostId 'coll_host'; Frame $guestId 'coll_guest'; break }
    continue
  }
  $res = @(TryTake $o "coll_$($o.Id)" 'ItemCollected|Collected' $true $GuestKM); $res | Select-Object -SkipLast 1; $by = "$($res[-1])"   # the guest far enough not to disturb its own (a page flies off)
  "collectible $Collectible $($o.Id) at ($($o.X), $($o.Y), $($o.Z)) d $($o.D): taken $(if ($by) { "yes by $by" } else { 'no' })"
  if ($by) { Start-Sleep 3; Frame $hostId 'coll_host'; Frame $guestId 'coll_guest'; break }
}
Phase 'S'
Start-Sleep $ObserveSec
Frame $hostId 's_end_host'; Frame $guestId 's_end_guest'
Phase 'F'

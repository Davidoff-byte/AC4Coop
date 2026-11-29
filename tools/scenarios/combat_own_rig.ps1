# S-combat-own choreography (beside S-link with Coop.Avatar=2, Coop.Guards=2, Coop.GuardKeyBind=1, Coop.ReplicaSpawn=1,
# Coop.OwnCombat=<arm>), Havana boot save:
#   A  both players at the soldier group nearest (33, -75) (host 4 m, guest 6 m from it); 30 s: the host owns the group
#   S  the guest goes 2 m from the host's soldier and provokes it on the Pilot pad: 2 pistol shots (Y), 10 attacks (X)
#      0.7 s apart; then 20 s
#   H  control: the host provokes its own soldier the same way; 15 s
# Marks both copies' "[Stats] owned" / "[Stats] owncombat" lines after each phase ("mark <phase> host|guest: ...",
# "fight <phase> host|guest: ...") and prints "phase <X> at host-relative times" for the oracle.
param([Parameter(Mandatory)][string]$Repo)
$pilot = Join-Path $Repo 'tools\pilot.py'
$gd = "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag"
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'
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
if ($ps.Count -ne 2) { "combat_own_rig: no two copies in the world"; Set-Content $stopFile "combat_own_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"combat_own_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
$havana = $sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500 -and [double]$sm.Groups[1].Value -ne 0
if (-not $havana) { "combat_own_rig: ABORT (not in Havana)"; Set-Content $stopFile "combat_own_rig abort: not Havana"; return }
function Rows($id, $r) {
  @(P $id scan --r $r | Select-Object -Skip 1 | ForEach-Object {
    $m = [regex]::Match($_, 'ent=([0-9A-F]{8}) kind=(\d) role=(\d+)\(([^)]*)\).*pos=\(([-\d.]+),([-\d.]+),([-\d.]+)\)')
    if ($m.Success) { [pscustomobject]@{ Ent = $m.Groups[1].Value; Kind = [int]$m.Groups[2].Value; Role = [int]$m.Groups[3].Value;
                                         X = [double]$m.Groups[5].Value; Y = [double]$m.Groups[6].Value; Z = [double]$m.Groups[7].Value } }
  })
}
function GroundNear($id, $t, $r) {
  foreach ($rr in @($r, ($r + 1), [math]::Max(1.5, $r - 1))) {
    foreach ($d in @(@(1, 0), @(-1, 0), @(0, 1), @(0, -1), @(0.7, 0.7), @(-0.7, -0.7), @(0.7, -0.7), @(-0.7, 0.7))) {
      $x = $t.X + $d[0] * $rr; $y = $t.Y + $d[1] * $rr
      $m = [regex]::Match("$(P $id ground $x $y ($t.Z + 3) | Select-Object -Last 1)", 'ground z=([-\d.]+)')
      if ($m.Success -and [math]::Abs([double]$m.Groups[1].Value - $t.Z) -lt 1.5) { return @($x, $y, ([double]$m.Groups[1].Value + 0.3)) }
    }
  }
  $null
}
$fighterRoles = @(1, 3, 5, 6, 15, 16, 17, 25, 28)
function Soldiers($id) { @(Rows $id 400 | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles } | Sort-Object { ($_.X - 33) * ($_.X - 33) + ($_.Y + 75) * ($_.Y + 75) }) }
$t = Soldiers $hostId | Select-Object -First 1
if (-not $t) { "combat_own_rig: ABORT (no fighter near Havana's soldier spot)"; Set-Content $stopFile "combat_own_rig abort: no fighter"; return }
$hp = GroundNear $hostId $t 4; $gp = GroundNear $guestId $t 6
if (-not $hp -or -not $gp) { "combat_own_rig: ABORT (no ground near $($t.Ent))"; Set-Content $stopFile "combat_own_rig abort: no ground"; return }
"group: $($t.Ent) at ($($t.X), $($t.Y), $($t.Z))"
function Go($id, $p, $who) { "  $who -> ($($p -join ', ')): $(P $id teleport $p[0] $p[1] $p[2] | Select-Object -Last 1)" }
function Mark($tag) {
  foreach ($r in @(@('host', $hostId), @('guest', $guestId))) {
    $log = Get-Content (Join-Path $gd "phase1_log_$($r[1]).txt")
    $l = $log | Select-String '\[Stats\] owned ' | Select-Object -Last 1
    $f = $log | Select-String '\[Stats\] owncombat ' | Select-Object -Last 1
    "mark $tag $($r[0]): $(if ($l) { $l.Line.Substring($l.Line.IndexOf('[Stats]')) } else { '(none)' })"
    "fight $tag $($r[0]): $(if ($f) { $f.Line.Substring($f.Line.IndexOf('[Stats]')) } else { '(none)' })"
  }
}
function PadShoot($id, $n) { for ($k = 0; $k -lt $n; ++$k) { P $id tap Y --sec 0.15 | Out-Null; Start-Sleep -Milliseconds 2500 } }
function PadAttack($id, $n) { for ($k = 0; $k -lt $n; ++$k) { P $id tap X --sec 0.12 | Out-Null; Start-Sleep -Milliseconds 700 } }
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }

"phase A at $(Get-Date -Format HH:mm:ss)"; Go $hostId $hp 'host'; Go $guestId $gp 'guest'; Start-Sleep 30; Mark 'A'
# S: the guest at the host's soldier where it is now
$now = Soldiers $hostId | Sort-Object { ($_.X - $t.X) * ($_.X - $t.X) + ($_.Y - $t.Y) * ($_.Y - $t.Y) } | Select-Object -First 1
if (-not $now) { $now = $t }
$g2 = GroundNear $guestId $now 2
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId): target $($now.Ent) at ($($now.X), $($now.Y), $($now.Z))"
if ($g2) { Go $guestId $g2 'guest' }
Start-Sleep 1
# Runs 1-3: pad taps near a calm soldier engaged a guard once in three runs. So the guest's player first hits the guest's
# own body of that guard with the engine's damage call (pilot lifehit, 5 life): the same hit-on-a-replica path a real
# blow takes (the SetLife hook), within 8 m of the guest's player. Then the pad attacks.
$gb = @(Rows $guestId 12 | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles } |
        Sort-Object { ($_.X - $now.X) * ($_.X - $now.X) + ($_.Y - $now.Y) * ($_.Y - $now.Y) }) | Select-Object -First 1
if ($gb) { "guest lifehit $($gb.Ent) at ($($gb.X), $($gb.Y), $($gb.Z)): $(P $guestId lifehit $gb.Ent 5 | Select-Object -Last 1)" } else { "guest lifehit: no guest body near the target" }
PadShoot $guestId 1; PadAttack $guestId 30   # run 4: after 10 taps the guest left combat and the guard (163/323, 0.8 m) waited: keep fighting through the window
Start-Sleep 4; Mark 'S'
"phase H at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
$h2 = GroundNear $hostId $now 2
if ($h2) { Go $hostId $h2 'host' }
Start-Sleep 1
PadShoot $hostId 1; PadAttack $hostId 4   # run 2: 10 attacks + 15 s got the host killed (a reload stalls the link)
Start-Sleep 8; Mark 'H'
"combat_own_rig: done, $(Get-Date -Format HH:mm:ss)"
Start-Sleep 6
Set-Content $stopFile "combat_own_rig done"

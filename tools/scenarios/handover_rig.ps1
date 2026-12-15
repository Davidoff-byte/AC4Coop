# S-handover choreography (beside S-link with Coop.Guards=2, Coop.GuardKeyBind=1, Coop.Avatar=1), Havana boot save:
#   A  both players 4-6 m from the host's fighter nearest Havana's soldier spot (33, -75): the host owns the group
#   B  the host goes to the arrival portal (103.76, -73.82, 2.21), ~70 m away: the guest (inside 50 m) claims the group
#   C  the guest goes to the portal and the host back to the group: the host claims it back
#   D  both at the group again: nobody moves it (an owner inside the radius keeps it)
# Each phase settles 20 s, then marks both copies' "[Stats] owned" line ("mark <phase> host|guest: ...").
param([Parameter(Mandatory)][string]$Repo, [int]$Settle = 20)
$pilot = Join-Path $Repo 'tools\pilot.py'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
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
if ($ps.Count -ne 2) { "handover_rig: no two copies in the world"; Set-Content $stopFile "handover_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"handover_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
$havana = $sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500 -and [double]$sm.Groups[1].Value -ne 0
if (-not $havana) { "handover_rig: ABORT (not in Havana: boot with the Havana save)"; Set-Content $stopFile "handover_rig abort: not Havana"; return }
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
$t = @(Rows $hostId 400 | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles } |
       Sort-Object { ($_.X - 33) * ($_.X - 33) + ($_.Y + 75) * ($_.Y + 75) }) | Select-Object -First 1
if (-not $t) { "handover_rig: ABORT (no fighter near Havana's soldier spot)"; Set-Content $stopFile "handover_rig abort: no fighter"; return }
$hp = GroundNear $hostId $t 4; $gp = GroundNear $guestId $t 6
if (-not $hp -or -not $gp) { "handover_rig: ABORT (no ground near $($t.Ent))"; Set-Content $stopFile "handover_rig abort: no ground"; return }
"group: $($t.Ent) at ($($t.X), $($t.Y), $($t.Z)); host spot ($($hp -join ', ')), guest spot ($($gp -join ', '))"
$portal = @(103.76, -73.82, 2.4)
function Go($id, $p, $who) { "  $who -> ($($p -join ', ')): $(P $id teleport $p[0] $p[1] $p[2] | Select-Object -Last 1)" }
function Mark($tag) {
  foreach ($r in @(@('host', $hostId), @('guest', $guestId))) {
    $log = Get-Content (Join-Path $gd "phase1_log_$($r[1]).txt")
    $l = $log | Select-String '\[Stats\] owned ' | Select-Object -Last 1
    $f = $log | Select-String '\[Stats\] ownedfar ' | Select-Object -Last 1
    "mark $tag $($r[0]): $(if ($l) { $l.Line.Substring($l.Line.IndexOf('[Stats]')) } else { '(none)' })"
    "far $tag $($r[0]): $(if ($f) { $f.Line.Substring($f.Line.IndexOf('[Stats]')) } else { '(none)' })"
  }
}
"phase A at $(Get-Date -Format HH:mm:ss)"; Go $hostId $hp 'host'; Go $guestId $gp 'guest'; Start-Sleep ($Settle + 10); Mark 'A'
"phase B at $(Get-Date -Format HH:mm:ss)"; Go $hostId $portal 'host'; Start-Sleep $Settle; Mark 'B'
"phase C at $(Get-Date -Format HH:mm:ss)"; Go $guestId $portal 'guest'; Go $hostId $hp 'host'; Start-Sleep $Settle; Mark 'C'
"phase D at $(Get-Date -Format HH:mm:ss)"; Go $guestId $gp 'guest'; Start-Sleep $Settle; Mark 'D'
"handover_rig: done, $(Get-Date -Format HH:mm:ss)"
Start-Sleep 6
Set-Content $stopFile "handover_rig done"

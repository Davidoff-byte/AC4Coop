# S-smoke choreography (beside S-link, Havana boot save; written 2026-12-09). Each throw is the pilot's `smoke --at`
# (sync/smoke DevThrow: the engine's spawn 0x01462DB0 with our player as the thrower, through the same watch a real
# throw passes):
#   A   both players at the soldier group nearest (33, -75) (host 4 m, guest 6 m from it); 30 s: the host owns the group
#   T   3 rounds, 10 s apart: the guest throws at the live soldier nearest it, then 5 s later the host throws at the live
#       soldier nearest it. Each target is a body the other copy also has (within 1.0 m). The throw lands at the
#       target's feet. Players stay where A put them.
# Prints "phase T at ... guestLogLine N hostLogLine M" and "throw <who> ..." lines for the judge (tools/smoke_judge.py).
param([Parameter(Mandatory)][string]$Repo)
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
if ($ps.Count -ne 2) { "smoke_rig: no two copies in the world"; Set-Content $stopFile "smoke_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"smoke_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
if (-not ($sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500 -and [double]$sm.Groups[1].Value -ne 0)) { "smoke_rig: ABORT (not in Havana)"; Set-Content $stopFile "smoke_rig abort: not Havana"; return }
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
function Live($id, $x, $y, $r) {
  @(Rows $id $r | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles } |
    Sort-Object { ($_.X - $x) * ($_.X - $x) + ($_.Y - $y) * ($_.Y - $y) })
}
function Me($id) { $m = [regex]::Match("$(P $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)'); if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value) } else { @(33, -75) } }
function Go($id, $p, $who) { "  $who -> ($($p -join ', ')): $(P $id teleport $p[0] $p[1] $p[2] | Select-Object -Last 1)" }
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function Send-Smoke($id, $who, $other) {
  $m = Me $id
  foreach ($c in @(Live $id $m[0] $m[1] 40)) {
    $o = Live $other $c.X $c.Y 40 | Where-Object { ($_.X - $c.X) * ($_.X - $c.X) + ($_.Y - $c.Y) * ($_.Y - $c.Y) -lt 1.0 } | Select-Object -First 1
    if ($o) {
      "throw $who at $($c.Ent) ($($c.X), $($c.Y), $($c.Z)) $(Get-Date -Format HH:mm:ss.fff): $(P $id smoke --at $c.X $c.Y $c.Z | Select-Object -Last 1)"
      return
    }
  }
  "throw $who`: no soldier within 40 m with a body on both copies"
}

$t = Live $hostId 33 -75 400 | Select-Object -First 1
if (-not $t) { "smoke_rig: ABORT (no fighter near Havana's soldier spot)"; Set-Content $stopFile "smoke_rig abort: no fighter"; return }
$hp = GroundNear $hostId $t 4; $gp = GroundNear $guestId $t 6
if (-not $hp -or -not $gp) { "smoke_rig: ABORT (no ground near $($t.Ent))"; Set-Content $stopFile "smoke_rig abort: no ground"; return }
"group: $($t.Ent) at ($($t.X), $($t.Y), $($t.Z))"
"phase A at $(Get-Date -Format HH:mm:ss)"; Go $hostId $hp 'host'; Go $guestId $gp 'guest'; Start-Sleep 30
"phase T at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
for ($i = 1; $i -le 3; ++$i) {
  Send-Smoke $guestId 'guest' $hostId; Start-Sleep 5
  Send-Smoke $hostId 'host' $guestId; Start-Sleep 10
}
Start-Sleep 6
"phase E at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
"smoke_rig: done, $(Get-Date -Format HH:mm:ss)"
Start-Sleep 6
Set-Content $stopFile "smoke_rig done"

# S-stealth choreography v3 (2026-11-30, before its first run): Havana rooftop guards, which detect a player on their
# roof on sight with no instigation (v1 ops/evidence/RUN-2026-11-10-X2/RESULT-round3.md: control detected at ~21 m on
# the roof at (-137.06, -56.75, 23.38)). Replaces stealth_rig.ps1 (B-1 .. B-4, run 1: soldiers at (51, -75), which
# reacted to no lone player). No notoriety is set.
#   0   both players go to the street near that roof: ground spots (top surface below 12 m) on a 40-55 m ring around it
#   R   the host scans for a rooftop soldier (fighter, z >= 15 m) within 60 m of the roof point: the target T
#   A   the host on the street 22-35 m (planar) from T, the guest on the street 33-50 m from T; 30 s: the host owns T
#   S   the provoker (the guest; -Baseline: the host) steps onto T's roof 12-14 m from T (t_step), 4 s, then ~8 m from T
#       (t_in), passive 25 s
#   E   the provoker goes back to its street spot
# Prints "phase S at ... guestLogLine N hostLogLine M", "phase E at ..." and the host's distance to T in S.
param([Parameter(Mandatory)][string]$Repo, [switch]$Baseline)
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
if ($ps.Count -ne 2) { "stealth_roof_rig: no two copies in the world"; Set-Content $stopFile "stealth_roof_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
if ($Baseline) { $provId = $hostId; $provName = 'host' } else { $provId = $guestId; $provName = 'guest' }
"stealth_roof_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)$(if ($Baseline) { ' (baseline: the host alone)' })"
function Pos($id) { $m = [regex]::Match("$(P $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)'); if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value, [double]$m.Groups[3].Value) } else { $null } }
$p0 = Pos $hostId
if (-not $p0 -or [math]::Abs($p0[0]) -gt 1500 -or $p0[0] -eq 0) { "stealth_roof_rig: ABORT (not in Havana)"; Set-Content $stopFile "stealth_roof_rig abort: not Havana"; return }
function Rows($id, $r) {
  @(P $id scan --r $r | Select-Object -Skip 1 | ForEach-Object {
    $m = [regex]::Match($_, 'ent=([0-9A-F]{8}) kind=(\d) role=(\d+)\(([^)]*)\).*pos=\(([-\d.]+),([-\d.]+),([-\d.]+)\)')
    if ($m.Success) { [pscustomobject]@{ Ent = $m.Groups[1].Value; Kind = [int]$m.Groups[2].Value; Role = [int]$m.Groups[3].Value;
                                         X = [double]$m.Groups[5].Value; Y = [double]$m.Groups[6].Value; Z = [double]$m.Groups[7].Value } }
  })
}
function Top($id, $x, $y) {   # the top surface under (x, y) between 0 and 60 m
  $m = [regex]::Match("$(P $id ground $x $y 30 --half 30 | Select-Object -Last 1)", 'ground z=([-\d.]+)')
  if ($m.Success) { [double]$m.Groups[1].Value } else { $null }
}
function Street($id, $cx, $cy, $rmin, $rmax, $avoid) {   # a street spot (top surface < 12 m) $rmin..$rmax from (cx, cy)
  foreach ($r in @($rmin, (($rmin + $rmax) / 2), $rmax)) {
    for ($k = 0; $k -lt 12; ++$k) {
      $a = $k * [math]::PI / 6; $x = $cx + $r * [math]::Cos($a); $y = $cy + $r * [math]::Sin($a)
      if ($avoid -and [math]::Sqrt(($x - $avoid[0]) * ($x - $avoid[0]) + ($y - $avoid[1]) * ($y - $avoid[1])) -lt 15) { continue }
      $z = Top $id $x $y
      if ($null -ne $z -and $z -lt 12) { return @($x, $y, ($z + 0.3)) }
    }
  }
  $null
}
function RoofNear($id, $t, $rs) {   # a spot on T's roof (top surface within 1.5 m of T's z) at one of the radii
  foreach ($r in $rs) {
    for ($k = 0; $k -lt 12; ++$k) {
      $a = $k * [math]::PI / 6; $x = $t.X + $r * [math]::Cos($a); $y = $t.Y + $r * [math]::Sin($a)
      $z = Top $id $x $y
      if ($null -ne $z -and [math]::Abs($z - $t.Z) -lt 1.5) { return @($x, $y, ($z + 0.3)) }
    }
  }
  $null
}
function Go($id, $p, $who) { "  $who -> ($(($p | ForEach-Object { [math]::Round($_, 2) }) -join ', ')): $(P $id teleport $p[0] $p[1] $p[2] | Select-Object -Last 1)" }
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function Planar($id, $t) { $p = Pos $id; if (-not $p) { return -1 }; [math]::Round([math]::Sqrt(($p[0] - $t.X) * ($p[0] - $t.X) + ($p[1] - $t.Y) * ($p[1] - $t.Y)), 1) }
$fighterRoles = @(1, 3, 5, 6, 15, 16, 17, 25, 28)

# 0: the street near the roof
$R0 = @(-137.06, -56.75)
$s0 = Street $hostId $R0[0] $R0[1] 40 55 $null
if (-not $s0) {   # far geometry may not answer: hop above the district first, then probe again
  "  no street answer from afar; hop to ($($R0[0] + 45), $($R0[1]), 35)"
  P $hostId teleport ($R0[0] + 45) $R0[1] 35 | Out-Null; Start-Sleep 1
  $s0 = Street $hostId $R0[0] $R0[1] 40 55 $null
}
if (-not $s0) { "stealth_roof_rig: ABORT (no street spot near the roof)"; Set-Content $stopFile "stealth_roof_rig abort: no street"; return }
"phase 0 at $(Get-Date -Format HH:mm:ss)"; Go $hostId $s0 'host'; Go $guestId $s0 'guest'; Start-Sleep 8
# R: the rooftop target
$roofs = @(Rows $hostId 120 | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles -and $_.Z -ge 15 } |
          Sort-Object { ($_.X - $R0[0]) * ($_.X - $R0[0]) + ($_.Y - $R0[1]) * ($_.Y - $R0[1]) })
"rooftop fighters within 120 m: $($roofs.Count) $(($roofs | Select-Object -First 4 | ForEach-Object { "$($_.Ent)@($([math]::Round($_.X,1)),$([math]::Round($_.Y,1)),$([math]::Round($_.Z,1)))" }) -join ' ')"
$t = $roofs | Select-Object -First 1
if (-not $t) { "stealth_roof_rig: ABORT (no rooftop fighter)"; Set-Content $stopFile "stealth_roof_rig abort: no rooftop fighter"; return }
$hS = Street $hostId $t.X $t.Y 22 35 $null
$gS = Street $guestId $t.X $t.Y 33 50 $hS
$p14 = RoofNear $provId $t @(14, 12, 16, 10)
$p8 = RoofNear $provId $t @(8, 7, 9, 6)
if (-not $hS -or -not $gS -or -not $p14 -or -not $p8) { "stealth_roof_rig: ABORT (spots: host street $([bool]$hS), guest street $([bool]$gS), roof 14 $([bool]$p14), roof 8 $([bool]$p8))"; Set-Content $stopFile "stealth_roof_rig abort: no spots"; return }
"target: $($t.Ent) at ($($t.X), $($t.Y), $($t.Z))"
"phase A at $(Get-Date -Format HH:mm:ss)"; Go $hostId $hS 'host'; Go $guestId $gS 'guest'; Start-Sleep 30
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId): target $($t.Ent) at ($($t.X), $($t.Y), $($t.Z))"
Go $provId $p14 $provName; Start-Sleep 4
Go $provId $p8 $provName
Start-Sleep 3
"host stands $(Planar $hostId $t) m from the target, the guest $(Planar $guestId $t) m"
Start-Sleep 22
"host stands $(Planar $hostId $t) m from the target, the guest $(Planar $guestId $t) m (end of S)"
"phase E at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
if ($Baseline) { Go $hostId $hS 'host' } else { Go $guestId $gS 'guest' }
Start-Sleep 5
"stealth_roof_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "stealth_roof_rig done"

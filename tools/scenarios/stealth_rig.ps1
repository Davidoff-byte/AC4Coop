# S-stealth choreography (beside S-link with Coop.Avatar=2, Coop.Guards=2, Coop.GuardKeyBind=1, Coop.ReplicaSpawn=1,
# Coop.OwnNear=<arm>, Log.Detect=1), Havana boot save. Written 2026-11-30, before the first run:
#   (v2, 2026-11-30 after run 1: the host waits 15 m off in A, not 4 m; in S the provoker steps to 14 m, 4 s, then 6 m)
#   A   the host 4 m from the soldier group nearest (33, -75), the guest 40 m from it (inside the sync radius, so its
#       bodies load and pair; outside the 30 m near radius); 30 s: the host owns the group
#   A2  the host steps back to 20 m from the target soldier; 5 s
#   S   the provoker (the guest; -Baseline: the host) makes its own player wanted (pilot notoriety max: the engine's
#       level-4 call), then teleports 6 m from the target soldier (its "[Pilot] teleport ... host T us" line is t_in),
#       stays passive 25 s
#   E   the provoker clears its notoriety and goes back to its phase-A spot
# Prints "phase S at ... guestLogLine N hostLogLine M" and "phase E at ..." (the judge's windows), the notoriety results
# and the host's distance to the target in S.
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
if ($ps.Count -ne 2) { "stealth_rig: no two copies in the world"; Set-Content $stopFile "stealth_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
if ($Baseline) { $provId = $hostId; $provName = 'host' } else { $provId = $guestId; $provName = 'guest' }
"stealth_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)$(if ($Baseline) { ' (baseline: the host alone)' })"
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
$havana = $sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500 -and [double]$sm.Groups[1].Value -ne 0
if (-not $havana) { "stealth_rig: ABORT (not in Havana)"; Set-Content $stopFile "stealth_rig abort: not Havana"; return }
function Rows($id, $r) {
  @(P $id scan --r $r | Select-Object -Skip 1 | ForEach-Object {
    $m = [regex]::Match($_, 'ent=([0-9A-F]{8}) kind=(\d) role=(\d+)\(([^)]*)\).*pos=\(([-\d.]+),([-\d.]+),([-\d.]+)\)')
    if ($m.Success) { [pscustomobject]@{ Ent = $m.Groups[1].Value; Kind = [int]$m.Groups[2].Value; Role = [int]$m.Groups[3].Value;
                                         X = [double]$m.Groups[5].Value; Y = [double]$m.Groups[6].Value; Z = [double]$m.Groups[7].Value } }
  })
}
function GroundNear($id, $t, $r) {
  foreach ($rr in @($r, ($r + 1), [math]::Max(1.5, $r - 1), ($r + 3), [math]::Max(1.5, $r - 3))) {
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
function Go($id, $p, $who) { "  $who -> ($($p -join ', ')): $(P $id teleport $p[0] $p[1] $p[2] | Select-Object -Last 1)" }
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function Dist($id, $t) {
  $m = [regex]::Match("$(P $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  if (-not $m.Success) { return -1 }
  [math]::Round([math]::Sqrt([math]::Pow([double]$m.Groups[1].Value - $t.X, 2) + [math]::Pow([double]$m.Groups[2].Value - $t.Y, 2)), 1)
}

$t = Soldiers $hostId | Select-Object -First 1
if (-not $t) { "stealth_rig: ABORT (no fighter near Havana's soldier spot)"; Set-Content $stopFile "stealth_rig abort: no fighter"; return }
# v2 (2026-11-30, S-stealth header): the host waits 15 m from the group in A (4 m got it into a fight with the group)
# B-3 (INVALID, rig abort): no ground 40 m from that run's target; the guest's spot may be 33-48 m off (beyond the 30 m
# near radius, inside the 60 m sync radius)
$h4 = GroundNear $hostId $t 15; $h20 = GroundNear $hostId $t 20
$g40 = $null; foreach ($gr in 40, 36, 44, 33, 48) { $g40 = GroundNear $guestId $t $gr; if ($g40) { break } }
if (-not $h4 -or -not $g40 -or -not $h20) { "stealth_rig: ABORT (no ground near $($t.Ent): 15 m $([bool]$h4), 40 m $([bool]$g40), 20 m $([bool]$h20))"; Set-Content $stopFile "stealth_rig abort: no ground"; return }
"group: $($t.Ent) at ($($t.X), $($t.Y), $($t.Z))"
"phase A at $(Get-Date -Format HH:mm:ss)"; Go $hostId $h4 'host'; Go $guestId $g40 'guest'; Start-Sleep 30
"phase A2 at $(Get-Date -Format HH:mm:ss)"; Go $hostId $h20 'host'; Start-Sleep 5
$now = Soldiers $hostId | Sort-Object { ($_.X - $t.X) * ($_.X - $t.X) + ($_.Y - $t.Y) * ($_.Y - $t.Y) } | Select-Object -First 1
if (-not $now) { $now = $t }
$p6 = GroundNear $provId $now 6; $p14 = GroundNear $provId $now 14
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId): target $($now.Ent) at ($($now.X), $($now.Y), $($now.Z))"
"$provName notoriety max: $(P $provId notoriety max | Select-Object -Last 1)"
if ($p14) { Go $provId $p14 $provName; Start-Sleep 4 } else { "  ${provName}: no ground 14 m from the target" }   # v2: the step (t_step)
if ($p6) { Go $provId $p6 $provName } else { "  ${provName}: no ground 6 m from the target" }
Start-Sleep 3
"host stands $(Dist $hostId $now) m from the target, the guest $(Dist $guestId $now) m"
Start-Sleep 22
"host stands $(Dist $hostId $now) m from the target, the guest $(Dist $guestId $now) m (end of S)"
"phase E at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
"$provName notoriety clear: $(P $provId notoriety clear | Select-Object -Last 1)"
if ($Baseline) { Go $hostId $h20 'host' } else { Go $guestId $g40 'guest' }
Start-Sleep 5
"stealth_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "stealth_rig done"

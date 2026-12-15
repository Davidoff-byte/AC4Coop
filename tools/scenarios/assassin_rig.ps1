# S-assassin choreography (3E, a measurement; beside S-link with the shipped ownership stack and Log.Detect=1), Havana
# boot save. Written 2026-11-30, before its first run. The soldiers near (33, -75) do not react to a calm player (v1
# conflict-gate 2026-11-17; S-stealth B-2 / B-4: 25 s at 6-7 m, nothing):
#   A   the host 15 m from the soldier nearest (33, -75) (T), the guest 33-48 m from it; 30 s: the host owns T
#   A2  the host steps back to 20 m from T; 5 s
#   S   the guest teleports 1.2 m from T (its "[Pilot] teleport ... host t us" line), waits 3 s (with OwnNear=1 the near
#       rule hands T to the guest after 1 s), taps X (attack: an assassination on an unaware guard), waits 10 s
#       (v3, 2026-12-01: the pilot's assassinate command instead of the X taps; see phase S below)
#   E   the guest goes back to its phase-A spot
# Prints "phase S at ... guestLogLine N hostLogLine M", "guest tap X at ...", "phase E at ...".
param([Parameter(Mandatory)][string]$Repo, [string]$Owner = '')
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
if ($ps.Count -ne 2) { "assassin_rig: no two copies in the world"; Set-Content $stopFile "assassin_rig: no two copies"; return }
# Shared rig (2026-12-01): act only on copies started for this run (rig.lock names its ASI), never on another session's
if ($Owner -and "$(Get-Content 'D:\AC4-RE\rig.lock' -ErrorAction SilentlyContinue)" -notlike "*$Owner*") { "assassin_rig: ABORT (rig.lock is not this run's)"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"assassin_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
if (-not ($sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500 -and [double]$sm.Groups[1].Value -ne 0)) { "assassin_rig: ABORT (not in Havana)"; Set-Content $stopFile "assassin_rig abort: not Havana"; return }
function Rows($id, $r) {
  @(P $id scan --r $r | Select-Object -Skip 1 | ForEach-Object {
    $m = [regex]::Match($_, 'ent=([0-9A-F]{8}) kind=(\d) role=(\d+)\(([^)]*)\).*pos=\(([-\d.]+),([-\d.]+),([-\d.]+)\)')
    if ($m.Success) { [pscustomobject]@{ Ent = $m.Groups[1].Value; Kind = [int]$m.Groups[2].Value; Role = [int]$m.Groups[3].Value;
                                         X = [double]$m.Groups[5].Value; Y = [double]$m.Groups[6].Value; Z = [double]$m.Groups[7].Value } }
  })
}
function GroundNear($id, $t, $r, $dzMax = 1.5) {   # 2026-12-07: $dzMax 0.8 for the close approaches (M3 run 2: 1.17 m > sub_1507E20 1 m)
  foreach ($rr in @($r, ($r + 1), [math]::Max(1.0, $r - 1), ($r + 3), [math]::Max(1.0, $r - 3))) {
    if ($dzMax -lt 1.5 -and $rr -gt 2.5) { continue }   # close approaches stay inside the 3 m range (0x0150810D)
    foreach ($d in @(@(1, 0), @(-1, 0), @(0, 1), @(0, -1), @(0.7, 0.7), @(-0.7, -0.7), @(0.7, -0.7), @(-0.7, 0.7))) {
      $x = $t.X + $d[0] * $rr; $y = $t.Y + $d[1] * $rr
      $m = [regex]::Match("$(P $id ground $x $y ($t.Z + 3) | Select-Object -Last 1)", 'ground z=([-\d.]+)')
      if ($m.Success -and [math]::Abs([double]$m.Groups[1].Value - $t.Z) -lt $dzMax) { return @($x, $y, ([double]$m.Groups[1].Value + 0.3)) }
    }
  }
  $null
}
$fighterRoles = @(1, 3, 5, 6, 15, 16, 17, 25, 28)
function Soldiers($id) { @(Rows $id 400 | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles } | Sort-Object { ($_.X - 33) * ($_.X - 33) + ($_.Y + 75) * ($_.Y + 75) }) }
function Go($id, $p, $who) { "  $who -> ($(($p | ForEach-Object { [math]::Round($_, 2) }) -join ', ')): $(P $id teleport $p[0] $p[1] $p[2] | Select-Object -Last 1)" }
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }

$t = Soldiers $hostId | Select-Object -First 1
if (-not $t) { "assassin_rig: ABORT (no fighter near Havana's soldier spot)"; Set-Content $stopFile "assassin_rig abort: no fighter"; return }
$h15 = GroundNear $hostId $t 15; $h20 = GroundNear $hostId $t 20
$g40 = $null; foreach ($gr in 40, 36, 44, 33, 48) { $g40 = GroundNear $guestId $t $gr; if ($g40) { break } }
if (-not $h15 -or -not $g40 -or -not $h20) { "assassin_rig: ABORT (no ground: 15 m $([bool]$h15), guest $([bool]$g40), 20 m $([bool]$h20))"; Set-Content $stopFile "assassin_rig abort: no ground"; return }
"group: $($t.Ent) at ($($t.X), $($t.Y), $($t.Z))"
"phase A at $(Get-Date -Format HH:mm:ss)"; Go $hostId $h15 'host'; Go $guestId $g40 'guest'; Start-Sleep 30
"phase A2 at $(Get-Date -Format HH:mm:ss)"; Go $hostId $h20 'host'; Start-Sleep 5
# the guest's own body of T where it stands now on the guest's copy
$gt = Soldiers $guestId | Sort-Object { ($_.X - $t.X) * ($_.X - $t.X) + ($_.Y - $t.Y) * ($_.Y - $t.Y) } | Select-Object -First 1
if (-not $gt) { $gt = $t }
# v2 (2026-11-30, after runs 1-2: lingering 1.2 m from the soldier for 3 s got the guest hit 2.2 s after arriving, so the
# taps fell in a hit reaction): first 8 m (calm, B-2 / B-4; the near rule hands it over meanwhile), 2.5 s, then 1.2 m
# and the taps at once
$p8 = GroundNear $guestId $gt 8
$p1 = GroundNear $guestId $gt 1.2 0.8
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId): target $($gt.Ent) at ($($gt.X), $($gt.Y), $($gt.Z)) on the guest"
if ($p8) { Go $guestId $p8 'guest'; Start-Sleep 2.5 } else { "  guest: no ground 8 m from the target" }
$now = @(Rows $guestId 60 | Where-Object { $_.Ent -eq $gt.Ent }) | Select-Object -First 1   # 2026-12-07: where it is now
if (-not $now) { $now = Soldiers $guestId | Sort-Object { ($_.X - $gt.X) * ($_.X - $gt.X) + ($_.Y - $gt.Y) * ($_.Y - $gt.Y) } | Select-Object -First 1; if ($now) { "  target $($gt.Ent) gone: now $($now.Ent)" } }   # M3 try 3: the engine freed it
if ($now) { $gt = $now; $p1n = GroundNear $guestId $gt 1.2 0.8; if ($p1n) { $p1 = $p1n } }
if ($p1) { Go $guestId $p1 'guest' } else { "  guest: no ground 1.2 m from the target" }
# Run 1 (2026-11-30): one 0.12 s tap left the guest's own alias at 0x30 (idle) throughout: the input did not act. Runs 2-3:
# three 0.3 s taps 1 s apart, the pad served, still idle.
# v3 (2026-12-01, pre-registered in docs/v2/evidence/combat3e-2026-12-01.md before its first run): the pilot's assassinate
# command (kCmdAssassinate, engine/assassin: the AI's own CanAssassinate / victim request / DoAssassinate) with the guest's
# player as the killer and its body of the target as the victim, on the player frame. Up to 3 tries 0.6 s apart; after a
# refusal the guest is put 0.9 m from the target first.
for ($k = 1; $k -le 3; ++$k) {
  $ar = "$(P $guestId assassinate $gt.Ent | Select-Object -Last 1)"
  "guest assassinate $k at $(Get-Date -Format HH:mm:ss): $ar"
  if ($ar -match 'step 0 ') { break }
  Start-Sleep -Milliseconds 600
  # 2026-12-07 (M3 tries 1-2 INVALID, infrastructure, oracle unchanged): the guard walks on (43 -> 49.7 m in 6 s), so
  # re-read where the guest's body of it stands now before stepping 0.9 m from it; before this the rig used phase S's spot
  $now = @(Rows $guestId 60 | Where-Object { $_.Ent -eq $gt.Ent }) | Select-Object -First 1
  if (-not $now) { $now = Soldiers $guestId | Sort-Object { ($_.X - $gt.X) * ($_.X - $gt.X) + ($_.Y - $gt.Y) * ($_.Y - $gt.Y) } | Select-Object -First 1; if ($now) { "  target $($gt.Ent) gone: now $($now.Ent)" } }
  if ($now) { $gt = $now; "  target now at ($($gt.X), $($gt.Y), $($gt.Z))" }
  $p09 = GroundNear $guestId $gt 0.9 0.8
  if ($p09) { Go $guestId $p09 'guest' }
}
Start-Sleep 10
"phase E at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Go $guestId $g40 'guest'
Start-Sleep 5
"assassin_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "assassin_rig done"

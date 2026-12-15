# S-kills-own choreography (beside S-link with Coop.Avatar=2, Coop.Guards=2, Coop.GuardKeyBind=1, Coop.ReplicaSpawn=1,
# Coop.OwnCombat=1, Coop.OwnConflict=1, Coop.ReplicaAliasKeep=1), Havana boot save. One kill per case, 8 s apart, each a
# lethal pilot lifehit (9999 life, the engine's damage write + kill on a body this copy simulates; on a replica body the
# life hook turns it into a request to the owner):
#   A   both players at the soldier group nearest (33, -75) (host 4 m, guest 6 m from it); 30 s: the host owns the group
#   HH  the host kills the soldier nearest its player (its own body; the host owns it after A)
#   GH  the guest kills the soldier nearest its player (its body of it is a replica of the host's), from where it stands
#   HG  the guest provokes the next one, 4 s, then the host kills its own body of it (a replica of the guest's)
#   GG  the guest provokes the nearest soldier (lifehit 5: the engagement hands it to the guest), 4 s, then kills it
#  Run order HH, GH, HG, GG (2026-12-09; before: HH, HG, GH, GG)
# Bodies within 1.5 m of a killed one are skipped (corpses). Prints "phase K at ... guestLogLine N hostLogLine M" for the
# judge and "kill <case> ..." per kill.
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
if ($ps.Count -ne 2) { "kills_own_rig: no two copies in the world"; Set-Content $stopFile "kills_own_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"kills_own_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
$havana = $sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500 -and [double]$sm.Groups[1].Value -ne 0
if (-not $havana) { "kills_own_rig: ABORT (not in Havana)"; Set-Content $stopFile "kills_own_rig abort: not Havana"; return }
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
$killed = New-Object System.Collections.ArrayList   # (x, y) of killed bodies, either copy
function NotCorpse($b) { foreach ($k in $killed) { if (($b.X - $k[0]) * ($b.X - $k[0]) + ($b.Y - $k[1]) * ($b.Y - $k[1]) -lt 2.25) { return $false } }; $true }
function Live($id, $x, $y, $r) {
  @(Rows $id $r | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles -and (NotCorpse $_) } |
    Sort-Object { ($_.X - $x) * ($_.X - $x) + ($_.Y - $y) * ($_.Y - $y) })
}
# A target near the player: up to 3 scans 1 s apart within 60 m, then the killer goes 3 m from it (run 1: 3 of 4 picks
# within 15 m found none; run 2: the soldiers had walked ~20 m off, 25 m scans on the guest held only civilians); when
# none, the raw scan's first lines go to the rig log
# Run 4: the guest's GH pick had no body on the host (not counted): a pick must have a live body on the other copy
# within 1.0 m ($pair is that body, for the caller; run 5: 2.5 m matched a neighbour of a guard whose host body the
# engine had freed; replicas track <= 1.00 m)
# -Stay (2026-12-09, GH): the killer does not walk up; lifehit takes any entity address, and walking up let the guest's
# fight focus land on the guard (OwnCombat engagement claim) before the kill (CG runs 1-3, eos-core.md)
function Pick($id, $who, $other, $avoid = $null, [switch]$Stay) {   # $avoid: (x, y) a pick stays >= 12 m from
  for ($try = 0; $try -lt 3; ++$try) {
    $m = Me $id
    $b = $null; $script:pair = $null
    foreach ($c in @(Live $id $m[0] $m[1] 60)) {
      if ($avoid -and (($c.X - $avoid[0]) * ($c.X - $avoid[0]) + ($c.Y - $avoid[1]) * ($c.Y - $avoid[1])) -lt 144) { continue }
      $o = Live $other $c.X $c.Y 60 | Where-Object { ($_.X - $c.X) * ($_.X - $c.X) + ($_.Y - $c.Y) * ($_.Y - $c.Y) -lt 1.0 } | Select-Object -First 1
      if ($o) { $b = $c; $script:pair = $o; break }
    }
    if ($b -and $Stay) { return $b }
    if ($b) {
      $p = GroundNear $id $b 3
      if ($p) { Go $id $p $who }
      Start-Sleep 2
      $now = Live $id $b.X $b.Y 60 | Where-Object { $_.Ent -eq $b.Ent } | Select-Object -First 1
      if ($now) { return $now } else { return $b }
    }
    $raw = @(P $id scan --r 60)
    "  pick $who try $($try + 1): no live fighter; me ($($m -join ', ')), scan $($raw.Count) lines: $(($raw | Select-Object -First 4) -join ' || ')"
    Start-Sleep 1
  }
  $null
}
function Me($id) { $m = [regex]::Match("$(P $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)'); if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value) } else { @(33, -75) } }
function Go($id, $p, $who) { "  $who -> ($($p -join ', ')): $(P $id teleport $p[0] $p[1] $p[2] | Select-Object -Last 1)" }
function Mark($tag) {
  foreach ($r in @(@('host', $hostId), @('guest', $guestId))) {
    $log = Get-Content (Join-Path $gd "phase1_log_$($r[1]).txt")
    $l = $log | Select-String '\[Stats\] owned ' | Select-Object -Last 1
    "mark $tag $($r[0]): $(if ($l) { $l.Line.Substring($l.Line.IndexOf('[Stats]')) } else { '(none)' })"
  }
}
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function Invoke-Kill($case, $id, $who, $b) {
  "kill $case by $who $($b.Ent) at ($($b.X), $($b.Y), $($b.Z)) $(Get-Date -Format HH:mm:ss.fff): $(P $id lifehit $b.Ent 9999 | Select-Object -Last 1)"
  [void]$killed.Add(@($b.X, $b.Y))
}

$sold = Live $hostId 33 -75 400
$t = $sold | Select-Object -First 1
if (-not $t) { "kills_own_rig: ABORT (no fighter near Havana's soldier spot)"; Set-Content $stopFile "kills_own_rig abort: no fighter"; return }
$hp = GroundNear $hostId $t 4; $gp = GroundNear $guestId $t 6
if (-not $hp -or -not $gp) { "kills_own_rig: ABORT (no ground near $($t.Ent))"; Set-Content $stopFile "kills_own_rig abort: no ground"; return }
"group: $($t.Ent) at ($($t.X), $($t.Y), $($t.Z))"
"phase A at $(Get-Date -Format HH:mm:ss)"; Go $hostId $hp 'host'; Go $guestId $gp 'guest'; Start-Sleep 30; Mark 'A'
"phase K at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
# Each case up to 3 tries (run 6: every case passed in some run, never all four in one; kills on guards with no body on
# the other copy and a player killed mid-phase cost the rest): a try counts when both logs show "[Own] body K dead here"
# for one NetId within 2 s of it (the judge decides the verdict on its own); 4 s between tries (runs 1-6: 8 s, and the
# players stood among the guards long enough to be killed)
function NewDead($id, $from) {
  @(Get-Content (Join-Path $gd "phase1_log_$id.txt") | Select-Object -Skip $from | ForEach-Object {
    $x = [regex]::Match($_, '\[Own\] body ([0-9A-F]{8}) dead here'); if ($x.Success) { $x.Groups[1].Value } })
}
function Try-Case($case, [scriptblock]$act, [switch]$GuestOwner) {
  for ($n = 1; $n -le 3; ++$n) {
    $h0 = LogLines $hostId; $g0 = LogLines $guestId
    & $act
    Start-Sleep 2
    $both = @(NewDead $hostId $h0 | Where-Object { $_ -in @(NewDead $guestId $g0) })
    if ($GuestOwner) {   # HG: only a guard the guest became owner of in this try (run 7: the host's latch kept it, an HH)
      $gl = @(Get-Content (Join-Path $gd "phase1_log_$guestId.txt") | Select-Object -Skip $g0)
      $both = @($both | Where-Object { $k = $_; @($gl | Where-Object { $_ -match "\[Own\] key 00000000$k replica -> owner" }).Count -gt 0 })
    }
    "  $case try $n`: dead on both copies: $(if ($both) { $both -join ',' } else { 'none' })"
    if ($both) { return }
    Start-Sleep 2
  }
}
Try-Case 'HH' {
  $b = Pick $hostId 'host' $guestId; $b | Where-Object { $_ -is [string] }; $b = $b | Where-Object { $_ -isnot [string] } | Select-Object -First 1
  if ($b) { Invoke-Kill 'HH' $hostId 'host' $b } else { "kill HH: no live soldier within 60 m of the host" }
}
Start-Sleep 4
# GH second (2026-12-09; was third, after HG): after HG the guest is in a fight, and its focus on the GH guard claimed it
# for the guest (OwnCombat engagement claim) before the kill, so the judge filed the kill as GG (CG runs 1-3: GH 0/0).
# Now before the guest fights at all, and from where the guest stands (-Stay).
Try-Case 'GH' {
  $b = Pick $guestId 'guest' $hostId -Stay; $b | Where-Object { $_ -is [string] }; $b = $b | Where-Object { $_ -isnot [string] } | Select-Object -First 1
  if ($b) { Invoke-Kill 'GH' $guestId 'guest' $b } else { "kill GH: no live soldier within 60 m of the guest" }
}
Start-Sleep 4
# HG third (second until 2026-12-09; GH's kill from a distance starts no guest fight), before the fight around the guest grows (run 4: the guest died before HG and reloaded): the guest goes 3 m
# from a soldier with bodies on both copies (run 3: no host body) >= 12 m from the host's player, which stays where it is
# (run 7: the host that walked up held the guard by its latch, an HH), provokes it (the engagement hands it to the
# guest), 4 s, then the host kills its body of it (now a replica) from where it stands
Try-Case 'HG' -GuestOwner {
  $hm = Me $hostId
  $b = Pick $guestId 'guest' $hostId $hm; $b | Where-Object { $_ -is [string] }; $b = $b | Where-Object { $_ -isnot [string] } | Select-Object -First 1
  $hb = $script:pair
  if ($b -and $hb) {
    "provoke HG $($b.Ent) (host body $($hb.Ent), the host stays at ($($hm -join ', '))): $(P $guestId lifehit $b.Ent 5 | Select-Object -Last 1)"; Start-Sleep 4
    $hNow = Live $hostId $hb.X $hb.Y 60 | Where-Object { $_.Ent -eq $hb.Ent } | Select-Object -First 1
    if (-not $hNow) { $hNow = $hb }
    Invoke-Kill 'HG' $hostId 'host' $hNow
  } else { "kill HG: no soldier with bodies on both copies >= 12 m from the host" }
}
Start-Sleep 4
Try-Case 'GG' {
  $b = Pick $guestId 'guest' $hostId; $b | Where-Object { $_ -is [string] }; $b = $b | Where-Object { $_ -isnot [string] } | Select-Object -First 1
  if ($b) {
    "provoke GG $($b.Ent): $(P $guestId lifehit $b.Ent 5 | Select-Object -Last 1)"; Start-Sleep 4
    Invoke-Kill 'GG' $guestId 'guest' $b
  } else { "kill GG: no live soldier within 60 m of the guest" }
}
Start-Sleep 10; Mark 'K'
"phase E at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
"kills_own_rig: done, $(Get-Date -Format HH:mm:ss)"
Start-Sleep 6
Set-Content $stopFile "kills_own_rig done"

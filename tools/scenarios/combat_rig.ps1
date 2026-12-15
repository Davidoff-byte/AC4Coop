# S-combat choreography (beside S-link, Coop.Avatar=2, Coop.Guards=1 and the arm's Coop.Combat): both players off the helm
# and onto the Dry Tortuga fort dock 4 m apart (as kill_rig.ps1); a census of what the host has loaded within 400 m. When
# role-1 (Templar) characters are loaded (run 1: 3 of 38; the rest is the Jackdaw's friendly crew, role 23), the guest is
# moved 3 m from the nearest one (ground checked) and both phases target role 1 only. The host's player stays on the dock
# (~73 m away) through phase S and is moved 10 m from that character only for phase C: in runs 4, 6 and 7 (host 10 m
# away from the start) the role-1 bodies killed the host's player in phase S and the checkpoint reload ended the test. Then
#   phase S (the guest provokes): the guest hits up to 3 live bound copies for 5 life each, 5 s apart, then waits 25 s.
#            Each hit is blocked on the guest and applied by the host (sync/guards), which calls combat::GuestHit.
#   phase C (context control, the host provokes): the host hits a target (one not used in S if there is one) for 5 life
#            and posts one fight trigger (stim 257) from Edward to it, then waits 25 s.
# After each phase it copies the host's last "[Stats] combat" line as "mark S: ..." / "mark C: ...".
param([Parameter(Mandatory)][string]$Repo, [int]$GuestHits = 3, [int]$Dmg = 5, [switch]$ToHavana)
$pilot = Join-Path $Repo 'tools\pilot.py'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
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
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'   # S-boot ends the run when this appears
if ($ps.Count -ne 2) { "combat_rig: no two copies in the world"; Set-Content $stopFile "combat_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"combat_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
# Where the save booted: Havana's own coordinate frame (|x| < 1500; the Havana save of 2026-11-15, 2.save sha256
# 6f03807b56..., boots near (78, -75)) or the open sea world (the Dry Tortuga save, (-4035, 4087), at the helm).
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
$havana = $sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500
"boot: host at ($($sm.Groups[1].Value), $($sm.Groups[2].Value), $($sm.Groups[3].Value)) -> $(if ($havana) { 'Havana' } else { 'sea world' })"
$saveDir = Join-Path $gd 'save3dmgames'; $save0 = (Get-Item (Join-Path $saveDir '2.save')).LastWriteTime
function BothInHavana {
  $hm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  $gm = [regex]::Match("$(P $guestId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  $ok = $hm.Success -and $gm.Success -and [math]::Abs([double]$hm.Groups[1].Value) -lt 1500 -and [double]$hm.Groups[1].Value -ne 0 -and
        [math]::Abs([double]$gm.Groups[1].Value) -lt 1500 -and [double]$gm.Groups[1].Value -ne 0
  "  host ($($hm.Groups[1].Value), $($hm.Groups[2].Value), $($hm.Groups[3].Value)) guest ($($gm.Groups[1].Value), $($gm.Groups[2].Value), $($gm.Groups[3].Value)) -> $(if ($ok) { 'Havana' } else { 'not both in Havana' })"
  $script:havana = $ok
}
if (-not $havana -and $ToHavana) {
  # Havana's own gate (BF-RW docs/research/AC4-TELEPORT.md s3, live 2026-11-21): 37 m from GEN_CityGate_FromCarSea_To_City_HAV
  # (-4351.2, 2166.1) the game opens "Havana - travel to this location?" and pauses; A fades, loads a transition World,
  # then Havana with Edward at HAV_Portal_CaribbeanSea_to_Havana_Arrival, raw (103.76, -73.82, 2.21). The save boots at
  # the Jackdaw's helm, so each copy's ship is moved to 30 m from the gate on the side BF-RW approached from (its ship
  # was at (-4372.5, 2196.2) at 37 m), then A is pressed. Teleporting into the zone (not sailing in) is UNVERIFIED.
  foreach ($id in @($hostId, $guestId)) { "gate: ship of $id to (-4368.6, 2190.7): $(P $id teleport -4368.6 2190.7 0 --ship | Select-Object -Last 1)" }
  Start-Sleep 6
  foreach ($id in @($hostId, $guestId)) { P $id tap A --sec 0.15 | Out-Null }
  Start-Sleep 20
  BothInHavana
  if (-not $havana) {   # the prompt may need the ship to move into the zone: a few seconds of sail, then A again
    foreach ($id in @($hostId, $guestId)) { P $id stick 0 1 --sec 4 | Out-Null }
    Start-Sleep 2
    foreach ($id in @($hostId, $guestId)) { P $id tap A --sec 0.15 | Out-Null }
    Start-Sleep 20
    BothInHavana
  }
  "gate route: $(if ($havana) { 'both copies in Havana' } else { 'failed; the map fast travel follows' }) at $(Get-Date -Format HH:mm:ss)"
}
if (-not $havana) {
  foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }; Start-Sleep 6
  foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }; Start-Sleep 4
  foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 1.5 | Out-Null }; Start-Sleep 4
  P $hostId teleport -4035.4 4087.2 3.0 | Select-Object -Last 1
  P $guestId teleport -4031.4 4087.2 3.0 --yaw 180 | Select-Object -Last 1
  if ($ToHavana) {
    # Map fast travel from the Dry Tortuga dock into Havana: v1 tools/sea_route.ps1's Dry Tortuga moves (cursor starts at
    # map ~(249,789)), which "end at the Havana docks (~(107,-77))" 3 of 3 times on 2026-11-25. Open loop, both copies.
    Start-Sleep 4
    foreach ($id in @($hostId, $guestId)) {
      P $id tap BACK --sec 0.15 | Out-Null; Start-Sleep 3          # map
      P $id tap RS --sec 0.15 | Out-Null; Start-Sleep 2            # world zoom
      P $id stick -0.1 -1 --sec 1.0 | Out-Null; Start-Sleep 0.5
      P $id stick 0.6 0.9 --sec 0.2 | Out-Null; Start-Sleep 0.5
      P $id stick 0.5 0.9 --sec 0.08 | Out-Null; Start-Sleep 0.5
      P $id stick 0.3 0.8 --sec 0.06 | Out-Null; Start-Sleep 1
      P $id tap X --sec 0.15 | Out-Null; Start-Sleep 1.5           # "fast travel"
      P $id tap A --sec 0.15 | Out-Null                            # confirm
      "fast travel sent: $id at $(Get-Date -Format HH:mm:ss)"
    }
    Start-Sleep 45
    "after fast travel:"; BothInHavana
  }
}
if ($ToHavana -and $havana) {   # keep the Havana checkpoint once the game has written it, as a boot save for later runs (never committed)
  Start-Sleep 15
  if ((Get-Item (Join-Path $saveDir '2.save')).LastWriteTime -gt $save0) {
    $keep = "D:\AC4-RE\saves\havana-checkpoint-$(Get-Date -Format yyyyMMdd-HHmmss)"
    New-Item -ItemType Directory -Force $keep | Out-Null; Copy-Item (Join-Path $saveDir '*') $keep -Force
    "havana checkpoint kept: $keep"
  } else { "havana checkpoint: 2.save not rewritten yet" }
}
Start-Sleep 5

function Rows($id, $r) {   # scan rows as objects: ent, kind, role, position
  @(P $id scan --r $r | Select-Object -Skip 1 | ForEach-Object {
    $m = [regex]::Match($_, 'ent=([0-9A-F]{8}) kind=(\d) role=(\d+)\(([^)]*)\).*pos=\(([-\d.]+),([-\d.]+),([-\d.]+)\)')
    if ($m.Success) { [pscustomobject]@{ Ent = $m.Groups[1].Value; Kind = [int]$m.Groups[2].Value; Role = [int]$m.Groups[3].Value;
                                         Name = $m.Groups[4].Value; X = [double]$m.Groups[5].Value; Y = [double]$m.Groups[6].Value;
                                         Z = [double]$m.Groups[7].Value; Line = "$_".Trim() } }
  })
}
$fighterRoles = @(1, 3, 5, 6, 15, 16, 17, 23, 25, 28)   # v1 IsFighterRole, the guard lane's filter
function Fighters($id, $only) {
  @(Rows $id 55 | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles -and (-not $only -or $_.Role -in $only) })
}
function Dist($a, $b) { [math]::Sqrt(($a.X - $b.X) * ($a.X - $b.X) + ($a.Y - $b.Y) * ($a.Y - $b.Y) + ($a.Z - $b.Z) * ($a.Z - $b.Z)) }
function Mark($tag) {
  $l = Get-Content (Join-Path $gd "phase1_log_$hostId.txt") | Select-String '\[Stats\] combat ' | Select-Object -Last 1
  "mark ${tag}: $(if ($l) { $l.Line.Substring($l.Line.IndexOf('[Stats]')) } else { '(no [Stats] combat line)' })"
}
function GroundNear($id, $t, $r) {   # a ground point about r m from t at t's height (+-1.5 m), or $null
  # Run 14: the guest found none at 3 m around a Havana soldier (the host did at 10 m), so it now also tries r +- 1 m and
  # the other diagonals.
  foreach ($rr in @($r, ($r + 1), [math]::Max(1.5, $r - 1))) {
    foreach ($d in @(@(1, 0), @(-1, 0), @(0, 1), @(0, -1), @(0.7, 0.7), @(-0.7, -0.7), @(0.7, -0.7), @(-0.7, 0.7))) {
      $x = $t.X + $d[0] * $rr; $y = $t.Y + $d[1] * $rr
      $g = P $id ground $x $y ($t.Z + 3) | Select-Object -Last 1
      $m = [regex]::Match("$g", 'ground z=([-\d.]+)')
      if ($m.Success -and [math]::Abs([double]$m.Groups[1].Value - $t.Z) -lt 1.5) { return @($x, $y, ([double]$m.Groups[1].Value + 0.3)) }
    }
  }
  $null
}
function GuestTx {   # the guest's "[FI] tx enter" lines so far (its own fight transitions, sync/combat GuestFightTick)
  @(Get-Content (Join-Path $gd "phase1_log_$guestId.txt") | Select-String -SimpleMatch '[FI] tx enter').Count
}
function PadShoot($id, $n) {   # pistol shots: Y on the Pilot pad (owner 2026-11-29: a shot draws the guards nearby)
  for ($k = 0; $k -lt $n; ++$k) { P $id tap Y --sec 0.15 | Out-Null; Start-Sleep -Milliseconds 2500 }   # run 16: 1 of 3 at 1.5 s
}
function PadAttack($id, $n) {   # real attacks: X on the Pilot pad (run 14: a DevTools DoEnterFight on a player's Edward lasts one frame)
  for ($k = 0; $k -lt $n; ++$k) { P $id tap X --sec 0.12 | Out-Null; Start-Sleep -Milliseconds 700 }
}

# Preconditions, checked before the phases so a broken run ends in minutes, not after -Minutes (S-boot's stop file).
function Abort($why) { "combat_rig: ABORT ($why) at $(Get-Date -Format HH:mm:ss)"; Set-Content $stopFile "combat_rig abort: $why"; exit 0 }
if ($ToHavana -and -not $havana) { Abort 'not both copies in Havana' }
$pupDeadline = (Get-Date).AddSeconds(60)
while (-not (Select-String -Path (Join-Path $gd "phase1_log_$hostId.txt") -SimpleMatch 'puppet of peer 1 spawned' -Quiet)) {
  if ((Get-Date) -gt $pupDeadline) { Abort "the host built no body for the guest in 60 s (run 17: every build refused)" }
  Start-Sleep 3
}

# census
$all = @(Rows $hostId 400)
"census host: $($all.Count) characters within 400 m"
$all | Group-Object { "kind=$($_.Kind) role=$($_.Role)($($_.Name))" } | Sort-Object Count -Descending | ForEach-Object { "  census $($_.Count) x $($_.Name)" }
$templars = @($all | Where-Object { $_.Role -eq 1 })   # scan rows come nearest first
if ($havana) {
  # v1's Havana soldiers stand around (30..36, -75) and fight once provoked (conflict-gate 2026-11-17). Target the fighter
  # (not the crew role 23) nearest that point, and only its role in both phases.
  $anchor = [pscustomobject]@{ X = 33.0; Y = -75.0; Z = 0.0 }
  $sold = @($all | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles -and $_.Role -ne 23 } |
            Sort-Object { ($_.X - $anchor.X) * ($_.X - $anchor.X) + ($_.Y - $anchor.Y) * ($_.Y - $anchor.Y) })
  foreach ($s in ($sold | Select-Object -First 8)) { "  soldier: $($s.Line)" }
  $templars = @($sold | Select-Object -First 1 | ForEach-Object { $r0 = $_.Role; $sold | Where-Object { $_.Role -eq $r0 } })
}
foreach ($t in $templars) { "  target role $($t.Role): $($t.Line)" }
$only = $null
if ($templars.Count) {
  $t = $templars[0]
  $gp = GroundNear $guestId $t 2; $hp = GroundNear $hostId $t 10
  if ($gp -and $hp) {
    "move: guest to ($($gp -join ', ')) around role-$($t.Role) $($t.Ent); the host stays put until phase C ($($hp -join ', '))"
    P $guestId teleport $gp[0] $gp[1] $gp[2] | Select-Object -Last 1
    $only = @($t.Role)
  } else { "move: no ground found near role-1 $($t.Ent) (guest $([bool]$gp), host $([bool]$hp)); staying at the dock" }
}
Start-Sleep 25   # the guards around the players get scanned, announced and bound

# phase S: the guest "fights" the nearest bound copy. A DevTools fight on the guest's own Edward lasts one frame (run 3:
# path 163 at +1, back at +2: the copy has no AI there), so the rig sends the fight intents the guest would send (pilot
# fi, sync/combat DevInjectIntent): enter, 3 attacks 3 s apart, one 5-life hit (the damage request path), and the exit
# after the wait. The host replays them on the puppet; the host player stays idle on the dock.
$used = @()
function HostSoldierNear($p) {   # the host's own body of the target role nearest p (its position now: soldiers patrol)
  @(Rows $hostId 150 | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $only }) | Sort-Object { Dist $_ $p } | Select-Object -First 1
}
$hs = $null
if ($havana -and $only) {
  # Havana (runs 15-16): copies bind poorly there (the guest's crowd is its own: 20 of 21 copies lost their bodies as the
  # guest moved), and an unbound local soldier keeps its own AI on the guest. The guards that matter are the host's, so
  # the guest goes 3 m from the host's soldier where it is now and fires its pistol (the shot relay, kGuestLoud).
  $hs = HostSoldierNear $templars[0]
  $t = $null
  if ($hs) {
    $g3 = GroundNear $guestId $hs 3
    if ($g3) { "guest to ($($g3 -join ', ')) 3 m from the host's soldier $($hs.Ent) at ($($hs.X), $($hs.Y), $($hs.Z)) : $(P $guestId teleport $g3[0] $g3[1] $g3[2] | Select-Object -Last 1)"; Start-Sleep 1 }
    PadShoot $guestId 4
    PadAttack $guestId 8   # run 19: with the copies bound (40 m) the guest's own Edward entered a real fight; keep it going
    "guest shots: Y x4 then X x8 near the host's soldier $($hs.Ent), $(Get-Date -Format HH:mm:ss)"
  } else { "phase S: no host soldier of role $($only -join ',') within 150 m of the host" }
}
if (-not $hs) { $t = Fighters $guestId $only | Select-Object -First 1 }
if ($t) {
  # First the guest's own Edward attacks for real (pad X, 6 presses); its fight transitions send the intents themselves.
  # Only when it never entered a fight does the rig inject them (the run 4-12 method).
  $tx0 = GuestTx
  # Run 15: the soldier patrols (12 m from the census spot by phase S), so the guest steps up to where it is now
  $g15 = GroundNear $guestId $t 1.5
  if ($g15) { "guest to ($($g15 -join ', ')) beside $($t.Ent) : $(P $guestId teleport $g15[0] $g15[1] $g15[2] | Select-Object -Last 1)"; Start-Sleep 1 }
  PadShoot $guestId 3
  PadAttack $guestId 6
  Start-Sleep 2
  $txReal = (GuestTx) - $tx0
  "guest real attacks: Y x3 then X x6 near $($t.Ent), own fight enters sent $txReal"
  if ($txReal -lt 1) {
    "guest fi enter $($t.Ent) role $($t.Role) : $(P $guestId fi enter $t.Ent | Select-Object -Last 1)"
    Start-Sleep 3
    foreach ($k in 1..3) { "guest fi attack $($t.Ent) : $(P $guestId fi attack $t.Ent | Select-Object -Last 1)"; Start-Sleep 3 }
  } else { PadAttack $guestId 6; Start-Sleep 3 }
  $r = P $guestId lifehit $t.Ent $Dmg | Select-Object -Last 1
  "guest lifehit $($t.Ent) role $($t.Role) : $r"
  if ($r -match 'life before (\d+) after (\d+)' -and $Matches[1] -eq $Matches[2] -and [int]$Matches[1] -gt 0) { $used += $t }   # blocked = a bound copy
}
"phase S: guest hits on bound copies $($used.Count), $(Get-Date -Format HH:mm:ss)"
Start-Sleep 25
Mark 'S'
"guest fi exit : $(P $guestId fi exit | Select-Object -Last 1)"
Start-Sleep 3

# phase C
$cands = @(Fighters $hostId $only)
if ($t) { $cands = @(Fighters $guestId $only) }   # the host is still far away; pick from the guest's view, then walk in
if ($hs) {                                        # Havana: the host's own soldier, where it is now (else where it was)
  $now = HostSoldierNear $hs
  $cands = if ($now) { @($now) } else { "phase C: the host's soldier not found again; going to its last spot"; @($hs) }
}
$c = $cands | Where-Object { $h = $_; -not @($used | Where-Object { (Dist $_ $h) -lt 1.5 }).Count } | Select-Object -First 1
if (-not $c) { $c = $cands | Select-Object -First 1 }
if ($c) {
  # Runs 8-12: a 5-life DevTools hit plus one fight trigger drew nothing; runs 12 and 14: a DevTools DoEnterFight on the
  # host's Edward lasted one frame. Since run 15 the host's Edward attacks for real (pad X) from 2 m. The oracle (V) is
  # unchanged; only the provocation is the game's own.
  $hp2 = GroundNear $hostId $c 2
  if ($hp2) { "host to ($($hp2 -join ', ')) beside $($c.Ent) for phase C : $(P $hostId teleport $hp2[0] $hp2[1] $hp2[2] | Select-Object -Last 1)"; Start-Sleep 3 }
  elseif ($hp) { "host to ($($hp -join ', ')) for phase C : $(P $hostId teleport $hp[0] $hp[1] $hp[2] | Select-Object -Last 1)"; Start-Sleep 3 }
  # $c may come from the guest's scan (its own entity pointers): resolve the host's body by position now that it is close
  $hc = @(Fighters $hostId $only) | Sort-Object { Dist $_ $c } | Select-Object -First 1
  PadShoot $hostId 3
  PadAttack $hostId 8
  "host real attacks: Y x3 then X x8 near $(if ($hc) { "$($hc.Ent) role $($hc.Role) at $([math]::Round((Dist $hc $c), 1)) m from the pick" } else { 'no host body found' })"
  if ($hc) {
    "host lifehit $($hc.Ent) role $($hc.Role) : $(P $hostId lifehit $hc.Ent $Dmg | Select-Object -Last 1)"
    "host stim $($hc.Ent) : $(P $hostId stim $hc.Ent | Select-Object -Last 1)"
  }
} else { "phase C: no host target" }
Start-Sleep 25
Mark 'C'
"combat_rig: done, $(Get-Date -Format HH:mm:ss)"
Start-Sleep 10   # the last stats line after the marks, then end the run (S-boot polls the stop file every 5 s)
Set-Content $stopFile "combat_rig done"

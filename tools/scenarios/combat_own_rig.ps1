# S-combat-own choreography (beside S-link with Coop.Avatar=2, Coop.Guards=2, Coop.GuardKeyBind=1, Coop.ReplicaSpawn=1,
# Coop.OwnCombat=<arm>), Havana boot save:
#   A  both players at the soldier group nearest (33, -75) (host 4 m, guest 6 m from it); 30 s: the host owns the group
#   S  the guest goes 2 m from the host's soldier and provokes it: the engine's damage call on its replica (pilot lifehit,
#      5 life), then passive 25 s, then it goes back to its start (from run 18; 16-17: until 4 hits or 24 s; runs
#      4-11: a pistol shot and 30 pad attacks, which killed the guards; 12: 27 s, the guest died; 13-15: 14 s)
#   H  native baseline: the host provokes its own soldier the same way; passive 9 s
# Marks both copies' "[Stats] owned" / "[Stats] owncombat" lines after each phase ("mark <phase> host|guest: ...",
# "fight <phase> host|guest: ...") and prints "phase <X> at host-relative times" for the oracle.
# -Swap (2026-11-29, coop-model.md 3C "the same with host and guest swapped"): the guest owns the group and the host
# provokes. A: the guest goes 4 m from the group while the host stays at its start (~68 m off, past the 57 m release),
# 30 s, so the guest claims the group; then the host goes 6 m from it, 15 s (its bodies load and pair). S: the host
# provokes a guest-owned soldier (a lifehit that its log shows as "[Own] hit on replica", up to 3 bodies), passive 25 s,
# then leaves to its start. H: the guest provokes its own soldier.
# -Native (2026-11-29, the native step-back baseline): phase A as usual (the host owns the group), then in S the host
# provokes its own soldier (no hand-over: the guard runs on its own AI where it always did), passive 25 s, leaves.
# -PadAttack (2026-12-06, S-gear-fight amendment 1, before its run 2): in S's 25 s window the provoker also taps pad X
# (0.12 s) every 2.5 s, 10 taps, so its player swings (and draws) while the guard attacks it (runs 4-11 did 30 such taps).
param([Parameter(Mandatory)][string]$Repo, [switch]$Swap, [switch]$Native, [switch]$PadAttack, [string]$Owner = '')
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
if ($ps.Count -ne 2) { "combat_own_rig: no two copies in the world"; Set-Content $stopFile "combat_own_rig: no two copies"; return }
# Shared rig (2026-12-01): act only on copies started for this run (rig.lock names its ASI), never on another session's
if ($Owner -and "$(Get-Content 'D:\AC4-RE\rig.lock' -ErrorAction SilentlyContinue)" -notlike "*$Owner*") { "combat_own_rig: ABORT (rig.lock is not this run's)"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
if ($Native) { $provId = $hostId; $provName = 'host'; $ownId = $hostId; $ownName = 'host' }
elseif ($Swap) { $provId = $hostId; $provName = 'host'; $ownId = $guestId; $ownName = 'guest' } else { $provId = $guestId; $provName = 'guest'; $ownId = $hostId; $ownName = 'host' }
"combat_own_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)$(if ($Swap) { ' (swap: the host provokes)' })"
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
$havana = $sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500 -and [double]$sm.Groups[1].Value -ne 0
$gm = [regex]::Match("$(P $provId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')   # the provoker's start, where it leaves to in phase S
$g0 = if ($gm.Success) { @([double]$gm.Groups[1].Value, [double]$gm.Groups[2].Value, ([double]$gm.Groups[3].Value + 0.3)) } else { $null }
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
$cands = @(Soldiers $ownId | Select-Object -First 5)
if (-not $cands.Count) { "combat_own_rig: ABORT (no fighter near Havana's soldier spot)"; Set-Content $stopFile "combat_own_rig abort: no fighter"; return }
# 2026-12-07 (P4 runs 3-4): the nearest soldier stood where no ground probe landed; try the next ones (up to 5)
foreach ($t in $cands) {
  $hp = GroundNear $ownId $t 4; $gp = GroundNear $provId $t 6   # the first owner 4 m, the provoker 6 m
  if ($hp -and $gp) { break }
  "combat_own_rig: no ground near $($t.Ent), next soldier"
}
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

if ($Swap) {
  "phase A at $(Get-Date -Format HH:mm:ss)"; Go $ownId $hp $ownName; Start-Sleep 30
  Go $provId $gp $provName; Start-Sleep 15; Mark 'A'
} else { "phase A at $(Get-Date -Format HH:mm:ss)"; Go $hostId $hp 'host'; Go $guestId $gp 'guest'; Start-Sleep 30; Mark 'A' }
# S: the guest at the host's soldier where it is now
$now = Soldiers $ownId | Sort-Object { ($_.X - $t.X) * ($_.X - $t.X) + ($_.Y - $t.Y) * ($_.Y - $t.Y) } | Select-Object -First 1
if (-not $now) { $now = $t }
$g2 = GroundNear $provId $now 2
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId): target $($now.Ent) at ($($now.X), $($now.Y), $($now.Z))"
if ($g2) { Go $provId $g2 $provName }
Start-Sleep 1
# Runs 1-3: pad taps near a calm soldier engaged a guard once in three runs. So the guest's player first hits the guest's
# own body of that guard with the engine's damage call (pilot lifehit, 5 life): the same hit-on-a-replica path a real
# blow takes (the SetLife hook), within 8 m of the guest's player. Then the pad attacks.
$cands = @(Rows $provId 12 | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles } |
        Sort-Object { ($_.X - $now.X) * ($_.X - $now.X) + ($_.Y - $now.Y) * ($_.Y - $now.Y) })
$gb = $cands | Select-Object -First 1
# Amendment 2026-12-05 (S-combat-own header): the provoker goes 2 m from that body first (the guard walks; runs 1-2 hit it
# from 7.8 m, past R-own-4's 8 m bar)
if ($gb) { $gp2 = GroundNear $provId $gb 2; if ($gp2) { Go $provId $gp2 "$provName (to the body)" } }
if ($gb) { "$provName lifehit $($gb.Ent) at ($($gb.X), $($gb.Y), $($gb.Z)): $(P $provId lifehit $gb.Ent 5 | Select-Object -Last 1)" } else { "$provName lifehit: no $provName body near the target" }
if ($Swap -and $gb) {   # the provocation must land on a replica (a request to the guest): else the next body, up to 3
  for ($n = 1; $n -lt 3 -and $n -lt $cands.Count; ++$n) {
    Start-Sleep 1
    $ok = @(Get-Content (Join-Path $gd "phase1_log_$provId.txt") | Select-Object -Last 400 | Where-Object { $_ -match "\[Own\] hit on replica [0-9A-F]{8}: .* body $($gb.Ent) " }).Count -gt 0
    "  $provName lifehit on $($gb.Ent): $(if ($ok) { 'a replica (request sent)' } else { 'not a replica here' })"
    if ($ok) { break }
    $gb = $cands[$n]
    "$provName lifehit $($gb.Ent) at ($($gb.X), $($gb.Y), $($gb.Z)): $(P $provId lifehit $gb.Ent 5 | Select-Object -Last 1)"
  }
}
# -Native from N5 (native runs N1-N4: the lifehit alone, with no attacker, engaged no guard in 4 of 4): the same
# provocation the ownership seed gives (R-own-5): stimuli 8 (sight) and 257 (fight trigger) from our player to the body
if ($Native -and $gb) {
  "  $provName stim 8 to $($gb.Ent): $(P $provId stim $gb.Ent --id 8 | Select-Object -Last 1)"
  "  $provName stim 257 to $($gb.Ent): $(P $provId stim $gb.Ent --id 257 | Select-Object -Last 1)"
}
# Runs 4-11 then shot once and attacked 30 times. Run 11's per-second lines (hp/dead added) show that this killed the guards
# C2 counts: the first engaged guard dead 0.8 s after its hand-over, right after the pistol shot; the next two after 6 and
# 11 s of pad attacks (hp 36 -> 28 -> dead); run 4's "waiting at 0.8 m in 163/323" matches a dead guard's frozen path.
# From run 12 (2026-11-29, before the run): after the lifehit the guest stays passive for the C2 window, so the guard it
# provoked can attack it. The oracle is unchanged.
# Run 12: the passive guest took 7 hits from the guard it provoked (+3.3 .. +22.2 s) and died at the 7th, and its checkpoint
# reload stalled the link (L6). From run 13 (before the run): passive 14 s (run 12: 4 hits by +13.3 s), then the guest goes
# back to where it started (run 12: (103.8, -73.8), ~68 m from the soldiers, past Havana's ~60 m cull), which ends that
# fight; the C2 window is still the phase S lines.
# Run 15 (same build as 13): 2 hits in those 14 s (+3.6, +12.6 s; the guard spent 6 s in path 377, stage 5, between them),
# so 14 s cuts C2's 25 s window short. From run 16 (before the run): passive until the guest's player has taken 4 hits or
# 24 s have passed, then it leaves. The stop rule cannot pass C2 by itself: a guard that never attacks leaves it 24 s.
# Run 16: two guards engaged and split the attacks 2/2, and the stop rule ended the window at 12.9 s. From run 18 (before
# the run), with L's reload exception in place (S-combat-own.ps1 header): passive for the whole 25 s C2 window, no stop
# rule; a guest killed in it reloads, which L allows.
$sLine = LogLines $provId
if ($PadAttack) { for ($k = 0; $k -lt 10; ++$k) { P $provId tap X --sec 0.12 | Out-Null; Start-Sleep -Milliseconds 2500 }; "  $provName pad X 10 taps" }
else { Start-Sleep 25 }
$hits = @(Get-Content (Join-Path $gd "phase1_log_$provId.txt") | Select-Object -Skip $sLine | Select-String -SimpleMatch '[Own] our player hit (').Count
"  $provName passive 25 s, hits on its player $hits"
if ($g0) { Go $provId $g0 "$provName (leaves)" } else { "  $provName (leaves): no start position" }
Start-Sleep 12; Mark 'S'
"phase H at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
$h2 = GroundNear $ownId $now 2
if ($h2) { Go $ownId $h2 $ownName }
Start-Sleep 1
# The native baseline, provoked the same way from run 12: the host's own damage call on its own soldier, then passive
# (runs 1-11: 1 shot + 4 attacks; run 2: 10 attacks + 15 s got the host killed, a reload stalls the link)
$hb = @(Rows $ownId 12 | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles } |
        Sort-Object { ($_.X - $now.X) * ($_.X - $now.X) + ($_.Y - $now.Y) * ($_.Y - $now.Y) }) | Select-Object -First 1
if ($hb) { "$ownName lifehit $($hb.Ent) at ($($hb.X), $($hb.Y), $($hb.Z)): $(P $ownId lifehit $hb.Ent 5 | Select-Object -Last 1)" } else { "$ownName lifehit: no $ownName body near the target" }
Start-Sleep 9; Mark 'H'
"combat_own_rig: done, $(Get-Date -Format HH:mm:ss)"
Start-Sleep 6
Set-Content $stopFile "combat_own_rig done"

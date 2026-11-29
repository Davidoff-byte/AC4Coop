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
$gd = "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag"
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
if ($ps.Count -ne 2) { "combat_rig: no two copies in the world"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"combat_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
# Where the save booted: Havana's own coordinate frame (|x| < 1500; the Havana save of 2026-11-15, 2.save sha256
# 6f03807b56..., boots near (78, -75)) or the open sea world (the Dry Tortuga save, (-4035, 4087), at the helm).
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
$havana = $sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500
"boot: host at ($($sm.Groups[1].Value), $($sm.Groups[2].Value), $($sm.Groups[3].Value)) -> $(if ($havana) { 'Havana' } else { 'sea world' })"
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
    $saveDir = Join-Path $gd 'save3dmgames'; $save0 = (Get-Item (Join-Path $saveDir '2.save')).LastWriteTime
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
    $sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
    $gm = [regex]::Match("$(P $guestId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
    $havana = $sm.Success -and $gm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500 -and [math]::Abs([double]$gm.Groups[1].Value) -lt 1500
    "after fast travel: host ($($sm.Groups[1].Value), $($sm.Groups[2].Value), $($sm.Groups[3].Value)) guest ($($gm.Groups[1].Value), $($gm.Groups[2].Value), $($gm.Groups[3].Value)) -> $(if ($havana) { 'Havana' } else { 'NOT in Havana' })"
    if ($havana) {   # keep the Havana checkpoint once the game has written it, as a boot save for later runs (never committed)
      Start-Sleep 15
      if ((Get-Item (Join-Path $saveDir '2.save')).LastWriteTime -gt $save0) {
        $keep = "D:\AC4-RE\saves\havana-checkpoint-$(Get-Date -Format yyyyMMdd-HHmmss)"
        New-Item -ItemType Directory -Force $keep | Out-Null; Copy-Item (Join-Path $saveDir '*') $keep -Force
        "havana checkpoint kept: $keep"
      } else { "havana checkpoint: 2.save not rewritten yet" }
    }
  }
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
  foreach ($d in @(@(1, 0), @(-1, 0), @(0, 1), @(0, -1), @(0.7, 0.7), @(-0.7, -0.7))) {
    $x = $t.X + $d[0] * $r; $y = $t.Y + $d[1] * $r
    $g = P $id ground $x $y ($t.Z + 3) | Select-Object -Last 1
    $m = [regex]::Match("$g", 'ground z=([-\d.]+)')
    if ($m.Success -and [math]::Abs([double]$m.Groups[1].Value - $t.Z) -lt 1.5) { return @($x, $y, ([double]$m.Groups[1].Value + 0.3)) }
  }
  $null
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
  $gp = GroundNear $guestId $t 3; $hp = GroundNear $hostId $t 10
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
$t = Fighters $guestId $only | Select-Object -First 1
if ($t) {
  "guest fi enter $($t.Ent) role $($t.Role) : $(P $guestId fi enter $t.Ent | Select-Object -Last 1)"
  Start-Sleep 3
  foreach ($k in 1..3) { "guest fi attack $($t.Ent) : $(P $guestId fi attack $t.Ent | Select-Object -Last 1)"; Start-Sleep 3 }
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
if ($hp) { "host to ($($hp -join ', ')) for phase C : $(P $hostId teleport $hp[0] $hp[1] $hp[2] | Select-Object -Last 1)"; Start-Sleep 4 }
$cands = @(Fighters $hostId $only)
$c = $cands | Where-Object { $h = $_; -not @($used | Where-Object { (Dist $_ $h) -lt 1.5 }).Count } | Select-Object -First 1
if (-not $c) { $c = $cands | Select-Object -First 1 }
if ($c) {
  # Runs 8-11 (both arms): a 5-life DevTools hit plus one fight trigger drew nothing, where runs 2-3 drew a fight. Since
  # run 12 the host's own Edward also really fights the target (IHumanGround enter 75/76 and 3 combos, 160): on the host
  # the target has its AI, so the fight is a real one. The oracle (V) is unchanged; only the provocation is stronger.
  $fr = Join-Path $env:TEMP 'scombat_phaseC.png'
  "host frame : $(P $hostId frame --out $fr | Select-Object -Last 1)"
  "host enter fight $($c.Ent) : $(P $hostId hg --can 75 --do 76 --arg "h:0x$($c.Ent)" | Select-Object -Last 1)"
  Start-Sleep 1
  foreach ($k in 1..3) { "host combo $($c.Ent) : $(P $hostId hg --do 160 --arg "0x$($c.Ent)" --arg 1 --arg 0 --arg 0 | Select-Object -Last 1)"; Start-Sleep 2 }
  "host lifehit $($c.Ent) role $($c.Role) : $(P $hostId lifehit $c.Ent $Dmg | Select-Object -Last 1)"
  "host stim $($c.Ent) : $(P $hostId stim $c.Ent | Select-Object -Last 1)"
} else { "phase C: no host target" }
Start-Sleep 25
Mark 'C'
"host exit fight : $(P $hostId hg --can 112 --do 113 --arg 0 | Select-Object -Last 1)"
"combat_rig: done, $(Get-Date -Format HH:mm:ss)"

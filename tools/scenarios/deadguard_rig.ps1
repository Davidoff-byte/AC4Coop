# S-deadguards choreography (docs/v2/evidence/dead-guards-2026-12-13.md addendum, 2026-12-13). Reproduces live s6, where
# 3 of 7 dead replicas idled on the HOST: the GUEST fought its own guards on foot with many soldiers around it and killed
# them one after another, 2-4 s apart, its puppet 0.5-3 m from the bodies on the host. kill_rig / kills_own_rig kill calm,
# unprovoked guards by lifehit with nobody near (dg-ctl: 7/7 held, 0 replays, even with ReplicaDieHold=0).
# Here: the guest raises notoriety to max (the soldiers come to it), the host stands 4 m away; each kill takes the
# guest's nearest live fighter within 6 m that has a body on the host within 1 m (provoked first with lifehit 5 when it
# is not already close), then lifehit 9999; next kill 3 s later. Prints "phase K at ... hostLogLine N" for the judge.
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
if ($ps.Count -ne 2) { "deadguard_rig: no two copies in the world"; Set-Content $stopFile "deadguard_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"deadguard_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
$havana = $sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500 -and [double]$sm.Groups[1].Value -ne 0
if (-not $havana) { "deadguard_rig: ABORT (not in Havana)"; Set-Content $stopFile "deadguard_rig abort: not Havana"; return }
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

$Kills = 8
"phase K at $(Get-Date -Format HH:mm:ss.fff) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
$g = Me $guestId
"host to 4 m from the guest: $(P $hostId teleport ($g[0] + 4) $g[1] (([regex]::Match("$(P $guestId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')).Groups[3].Value) | Select-Object -Last 1)"
"guest notoriety max: $(P $guestId notoriety max | Select-Object -Last 1)"
Start-Sleep 12   # the soldiers come and engage the guest
$done = 0
for ($k = 0; $k -lt ($Kills + 6) -and $done -lt $Kills; ++$k) {
  if (Test-Path $stopFile) { "deadguard_rig: stop file"; break }
  $m = Me $guestId
  $b = $null; $o = $null
  foreach ($c in @(Live $guestId $m[0] $m[1] 30)) {
    $o = Live $hostId $c.X $c.Y 30 | Where-Object { ($_.X - $c.X) * ($_.X - $c.X) + ($_.Y - $c.Y) * ($_.Y - $c.Y) -lt 1.0 } | Select-Object -First 1
    if ($o) { $b = $c; break }
  }
  if (-not $b) { "  kill $k : no fighter with a host body within 30 m of the guest ($($m -join ', '))"; Start-Sleep 3; continue }
  $d = [math]::Sqrt(($b.X - $m[0]) * ($b.X - $m[0]) + ($b.Y - $m[1]) * ($b.Y - $m[1]))
  if ($d -gt 6) {
    "  provoke $($b.Ent) at $([math]::Round($d, 1)) m: $(P $guestId lifehit $b.Ent 5 | Select-Object -Last 1)"
    Start-Sleep 4
    $m = Me $guestId
    $now = Live $guestId $b.X $b.Y 30 | Where-Object { $_.Ent -eq $b.Ent } | Select-Object -First 1
    if ($now) { $b = $now }
    $d = [math]::Sqrt(($b.X - $m[0]) * ($b.X - $m[0]) + ($b.Y - $m[1]) * ($b.Y - $m[1]))
  }
  "kill $done by guest $($b.Ent) (host body $($o.Ent)) at $([math]::Round($d, 1)) m from the guest $(Get-Date -Format HH:mm:ss.fff): $(P $guestId lifehit $b.Ent 9999 | Select-Object -Last 1)"
  [void]$killed.Add(@($b.X, $b.Y))
  $done++
  Start-Sleep 3
}
Start-Sleep 12   # the last corpse's 10 s timeout
"guest notoriety clear: $(P $guestId notoriety clear | Select-Object -Last 1)"
"deadguard_rig: done, kills $done, $(Get-Date -Format HH:mm:ss)"

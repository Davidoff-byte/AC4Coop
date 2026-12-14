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
# rig v3: a pilot call that cannot open the copy's pad section ("Local\ac4pilot-pad-<pid> not found", once in dg2-hold0 on
# the guest whose log shows the section made at 0.5 s) is retried 3 times 2 s apart and logged, instead of failing the step
function P {
  param([Parameter(ValueFromRemainingArguments)]$a)
  for ($t = 0; $t -lt 4; ++$t) {
    $r = @(& py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1)
    if (-not ("$r" -match 'ac4pilot-\w+-\d+ not found')) { return $r }
    [Console]::Out.WriteLine("  pilot retry $($t + 1) ($($a -join ' ')): $("$r".Trim())")
    Start-Sleep 2
  }
  $r
}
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
# rig v3 (2026-12-13, before its first run). dg2-hold0/1 (rig v2): 8 kills, 4 replica deaths on each copy, only 2 of 8
# from the s6 pre-state (Ground path 4/26/27 on the replica). v3, per kill: the guest goes 2.5 m from the target (so its
# puppet stands beside the replica on the host, as s6's 0.5-3 m), posts the native fight trigger (stim 257: the engine's
# own PostFightStim layout with Edward as the source) and the engagement hit (lifehit 5, kills_own_rig GG: hands the
# soldier to the guest), then waits up to $PathWaitSec for the HOST body's path to read 4/26/27 in the host's
# "[Combat] near the puppet" lines (sync/combat.cpp, every 2 s, the 4 nearest bodies), and kills it either way; the wait
# result is printed ("path wait ok|timeout ..."). Not `fi enter/attack`: that injects a sync/combat intent for a Guards=1
# bound copy (dev/pilot.cpp kCmdFightIntent -> DevInjectIntent), not the engine's own fight.
$PathWaitSec = 15
$hostLog = Join-Path $gd "phase1_log_$hostId.txt"
function HostPath($ent, $fromLine) {   # the newest path the host logged for body $ent after line $fromLine, or $null
  $lines = @(Get-Content $hostLog | Select-Object -Skip $fromLine | Select-String -SimpleMatch '[Combat] near the puppet')
  for ($i = $lines.Count - 1; $i -ge 0; --$i) {
    $m = [regex]::Match($lines[$i].Line, "$ent@[\d.]+m path (\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)")
    if ($m.Success) { return @(1..6 | ForEach-Object { [int]$m.Groups[$_].Value }) }
  }
  $null
}
function AltFighter($fromLine, $skip) {   # rig v4: (guest row, host row, path) of a body the host logs at 4/26, or $null
  $lines = @(Get-Content $hostLog | Select-Object -Skip $fromLine | Select-String -SimpleMatch '[Combat] near the puppet')
  if (-not $lines.Count) { return $null }
  $hits = [regex]::Matches($lines[$lines.Count - 1].Line, '([0-9A-F]{8})@[\d.]+m path (\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)')
  $cand = @($hits | Where-Object { $_.Groups[1].Value -ne $skip -and [int]$_.Groups[5].Value -eq 4 -and [int]$_.Groups[6].Value -eq 26 })
  if (-not $cand.Count) { return $null }
  $hostRows = @(Rows $hostId 40)
  foreach ($c in $cand) {
    $hr = $hostRows | Where-Object { $_.Ent -eq $c.Groups[1].Value } | Select-Object -First 1
    if (-not $hr -or -not (NotCorpse $hr)) { continue }
    $gr = Live $guestId $hr.X $hr.Y 40 | Where-Object { ($_.X - $hr.X) * ($_.X - $hr.X) + ($_.Y - $hr.Y) * ($_.Y - $hr.Y) -lt 1.0 } | Select-Object -First 1
    if ($gr) { return @($gr, $hr, @(2..7 | ForEach-Object { [int]$c.Groups[$_].Value })) }
  }
  $null
}
"phase K at $(Get-Date -Format HH:mm:ss.fff) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
$g = Me $guestId
"host to 4 m from the guest: $(P $hostId teleport ($g[0] + 4) $g[1] (([regex]::Match("$(P $guestId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')).Groups[3].Value) | Select-Object -Last 1)"
"guest notoriety max: $(P $guestId notoriety max | Select-Object -Last 1)"
Start-Sleep 8
$done = 0; $preOk = 0
# rig v4: up to $MaxKills kills until $Kills are done AND $WantOk of them were path-ok (V needs >= 3 from 4/26/27)
$MaxKills = 12; $WantOk = 4
for ($k = 0; $k -lt ($MaxKills + 6) -and $done -lt $MaxKills -and ($done -lt $Kills -or $preOk -lt $WantOk); ++$k) {
  if (Test-Path $stopFile) { "deadguard_rig: stop file"; break }
  $m = Me $guestId
  $b = $null; $o = $null
  foreach ($c in @(Live $guestId $m[0] $m[1] 40)) {
    $o = Live $hostId $c.X $c.Y 40 | Where-Object { ($_.X - $c.X) * ($_.X - $c.X) + ($_.Y - $c.Y) * ($_.Y - $c.Y) -lt 1.0 } | Select-Object -First 1
    if ($o) { $b = $c; break }
  }
  if (-not $b) { "  kill $k : no fighter with a host body within 40 m of the guest ($($m -join ', '))"; Start-Sleep 3; continue }
  $p = GroundNear $guestId $b 2.5
  if ($p) { Go $guestId $p 'guest' }
  $from = (LogLines $hostId)
  "  fight $($b.Ent) (host body $($o.Ent)): stim $(P $guestId stim $b.Ent --id 257 | Select-Object -Last 1) | provoke $(P $guestId lifehit $b.Ent 5 | Select-Object -Last 1)"
  $t0 = Get-Date; $path = $null; $ok = $false; $swapped = ''
  while (((Get-Date) - $t0).TotalSeconds -lt $PathWaitSec) {
    Start-Sleep 1
    $path = HostPath $o.Ent $from
    if ($path -and $path[3] -eq 4 -and $path[4] -eq 26) { $ok = $true; break }
    # rig v4 (2026-12-14): the stim + provoke target reached 4/26/27 on 1 of 8 kills in dg-ctx control (hold 0 ctx 0:
    # 2 x 0/0/0/0/0/0 = not in the Ground context, 5 x not among the host's 4 logged bodies), 5 of 8 and 3 of 8 in the
    # ctx arms. The soldiers the guest's notoriety pulled in are in that state on their own: after 2 s, take any body the
    # host's newest "near the puppet" line (after $from) shows at 4/26 that has a live, uncorpsed pair on the guest
    # within 1 m. The wait still reports the path of the body actually killed.
    if (((Get-Date) - $t0).TotalSeconds -ge 2) {
      $alt = AltFighter $from $o.Ent
      if ($alt) { $b = $alt[0]; $o = $alt[1]; $path = $alt[2]; $ok = $true; $swapped = " (swapped to a body already at 4/26)"; break }
    }
  }
  $ps6 = if ($path) { $path -join '/' } else { 'none logged' }
  "  path wait $(if ($ok) { 'ok' } else { 'timeout' }) after $([math]::Round(((Get-Date) - $t0).TotalSeconds, 1)) s: host body $($o.Ent) path $ps6$swapped"
  if ($ok) { $preOk++ }
  if ($swapped) { $p = GroundNear $guestId $b 2.5; if ($p) { Go $guestId $p 'guest' } }
  $m = Me $guestId
  $now = Live $guestId $b.X $b.Y 40 | Where-Object { $_.Ent -eq $b.Ent } | Select-Object -First 1
  if ($now) { $b = $now }
  $d = [math]::Sqrt(($b.X - $m[0]) * ($b.X - $m[0]) + ($b.Y - $m[1]) * ($b.Y - $m[1]))
  "kill $done by guest $($b.Ent) (host body $($o.Ent)) at $([math]::Round($d, 1)) m from the guest $(Get-Date -Format HH:mm:ss.fff): $(P $guestId lifehit $b.Ent 9999 | Select-Object -Last 1)"
  [void]$killed.Add(@($b.X, $b.Y))
  $done++
  Start-Sleep 3
}
Start-Sleep 12   # the last corpse's 10 s timeout
"guest notoriety clear: $(P $guestId notoriety clear | Select-Object -Last 1)"
"deadguard_rig: done, kills $done, path wait ok $preOk, $(Get-Date -Format HH:mm:ss)"

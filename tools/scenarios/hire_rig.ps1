# S-hire choreography (beside S-link, Havana boot save; from the scratch rig of HiredSync runs 66-67, 2026-12-06;
# committed 2026-12-09). The guest hires, the host watches:
#   D   dancers: the guest walks to the courtesan group at (52.6, -70.6), hires it (B), walks ~45 m to (98, -74).
#       8 s later, at the same moment: the courtesans within 5 m of the guest on the guest's copy ("D near guest") and on
#       the host's copy around the guest's position ("D near host"), and the courtesans within 5 m of the group spot on
#       the host ("D spot host"). Then the [Hire] pairs (guest "ours <id> body" + host "<id> paired: body") are sampled
#       35 s while the guest walks back and forth (tools\pair_bodies.py).
#   L   left behind: the guest teleports to the brutes (~165 m); 15 s later the host's "replica dies as its owner" count
#       since phase L began, and the guest's "left behind" lines.
#   B   brutes: the host teleports near, the guest hires the mercenary group at (-68.3, -24.8), walks to (-61, -8);
#       the same counts ("B near guest" / "B near host", mercenaries) and 30 s of pairs.
# The judge is S-hire.ps1 (it reads these lines).
param([Parameter(Mandatory)][string]$Repo)
$pilot = Join-Path $Repo 'tools\pilot.py'; $pairPy = Join-Path $Repo 'tools\pair_bodies.py'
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
if ($ps.Count -ne 2) { "hire_rig: no two copies in the world"; Set-Content $stopFile "hire_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
$gl = Join-Path $gd "phase1_log_$guestId.txt"; $hl = Join-Path $gd "phase1_log_$hostId.txt"
"hire_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
function Me($id) { $m = [regex]::Match("$(P $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)'); if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value) } else { $null } }
$h0 = Me $hostId
if (-not $h0 -or [math]::Abs($h0[0]) -ge 1500 -or $h0[0] -eq 0) { "hire_rig: ABORT (not in Havana)"; Set-Content $stopFile "hire_rig abort: not Havana"; return }
function Count($id, $role, $x, $y) { @(P $id scan --r 5 --at $x $y | Select-String $role).Count }
function Pairs($from) {   # "ours <id>: role r body <ent>" on the guest + "<id> (role r, peer p's) paired: body <ent>" on the host
  $o = @{}; foreach ($m in (Select-String -Path $gl -Pattern '\[Hire\] ours (\w+): role \d+ body (\w+)' | Select-Object -Skip $from)) { $o[$m.Matches[0].Groups[1].Value] = $m.Matches[0].Groups[2].Value }
  $r = @(); foreach ($m in (Select-String -Path $hl -Pattern '\[Hire\] (\w+) \(role \d+, peer \d+''s\) paired: body (\w+)')) { $id = $m.Matches[0].Groups[1].Value; if ($o[$id]) { $r += "${guestId}:$($o[$id]):${hostId}:$($m.Matches[0].Groups[2].Value)" } }
  $r
}
function Hire($sx, $sy, $role) {   # walk up to the group, step next to its nearest member, tap B
  P $guestId goto ($sx + 2.9) $sy --tol 1.2 --timeout 70 | Select-Object -Last 1
  $me = Me $guestId
  $near = @(P $guestId scan --r 6 | Select-String $role)
  "near ${role}s: $($near.Count)"
  if ($near.Count -and $me) {
    $nm = [regex]::Match($near[0].Line, 'pos=\(([-\d.]+),([-\d.]+)'); $tx = [double]$nm.Groups[1].Value; $ty = [double]$nm.Groups[2].Value
    $dx = $tx - $me[0]; $dy = $ty - $me[1]; $d = [math]::Sqrt($dx * $dx + $dy * $dy)
    if ($d -gt 1.2) { P $guestId goto ($me[0] + $dx * ($d - 1.0) / $d) ($me[1] + $dy * ($d - 1.0) / $d) --tol 0.5 --speed 0.3 --timeout 15 | Select-Object -Last 1 }
  }
  P $guestId tap B --sec 0.1 | Out-Null
  Start-Sleep 2
}
function Counts($tag, $role, $sx, $sy) {
  $g = Me $guestId
  if (-not $g) { "$tag counts: no guest position"; return }
  "$tag near guest $(Count $guestId $role $g[0] $g[1]) near host $(Count $hostId $role $g[0] $g[1]) spot host $(Count $hostId $role $sx $sy) at ($($g -join ', ')) $(Get-Date -Format HH:mm:ss)"
}

"== D dancers $(Get-Date -Format HH:mm:ss)"
Hire 52.6 -70.6 'Courtesan'
P $guestId goto 70 -95 --tol 1.5 --timeout 40 | Select-Object -Last 1
P $guestId goto 98 -74 --tol 1.5 --timeout 40 | Select-Object -Last 1
Start-Sleep 8
Counts 'D' 'Courtesan' 52.6 -70.6
$dp = Pairs 0; "D pairs: $($dp.Count)"
$j = Start-Job { param($s, $p) py -3.14 $s 35 @p } -ArgumentList $pairPy, $dp
Start-Sleep 2; P $guestId goto 80 -74 --tol 2 --timeout 25 | Select-Object -Last 1; P $guestId goto 98 -74 --tol 2 --timeout 25 | Select-Object -Last 1
Receive-Job $j -Wait | ForEach-Object { "D pair $_" }
"== L left behind $(Get-Date -Format HH:mm:ss)"
$nG = @(Select-String -Path $gl -Pattern '\[Hire\] ours').Count
$nDeaths = @(Select-String -Path $hl -Pattern 'replica dies as its owner').Count
P $guestId teleport -62 -24 9 | Select-Object -Last 1
Start-Sleep 15
"L host deaths since phase L: $(@(Select-String -Path $hl -Pattern 'replica dies as its owner').Count - $nDeaths)"
Select-String -Path $gl -Pattern '\[Hire\] \w+ \(role \d+, body \w+\) (left behind|back)' | ForEach-Object { "L guest $($_.Line.Trim())" }
"== B brutes $(Get-Date -Format HH:mm:ss)"
P $hostId teleport -50 -24 9 | Select-Object -Last 1; Start-Sleep 6
Hire -68.3 -24.8 'Mercenary'
P $guestId goto -61 -24 --tol 1 --timeout 15 | Select-Object -Last 1; P $guestId goto -61 -8 --tol 1.5 --timeout 30 | Select-Object -Last 1
Start-Sleep 8
Counts 'B' 'Mercenary' -68.3 -24.8
$bp = Pairs $nG; "B pairs: $($bp.Count)"
$j = Start-Job { param($s, $p) py -3.14 $s 30 @p } -ArgumentList $pairPy, $bp
Start-Sleep 2; P $guestId goto -62 -24 --tol 1.5 --timeout 25 | Select-Object -Last 1; P $guestId goto -55 -24 --tol 1.5 --timeout 15 | Select-Object -Last 1
Receive-Job $j -Wait | ForEach-Object { "B pair $_" }
"== stats"; Select-String -Path $gl, $hl -Pattern '\[Stats\] hire' | Group-Object Filename | ForEach-Object { $_.Group[-1].Line }
"hire_rig: done, $(Get-Date -Format HH:mm:ss)"
Start-Sleep 6
Set-Content $stopFile "hire_rig done"

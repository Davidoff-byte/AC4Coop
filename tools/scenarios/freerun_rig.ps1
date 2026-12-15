# S-freerun choreography (run by S-freerun.ps1 beside S-link): Havana. Once both copies are in the world, both players
# go to a street spot 40-55 m from the rooftop point (-137.06, -56.75) (the S-stealth roof), the guest 6 m beside the
# host. The host then free-runs with the virtual pad: RT + A held with the left stick forward (the game's free-run up:
# it climbs any wall it meets and runs over roofs), turns by the right stick, side runs, short stops, and climbing
# intents (pilot climb: up / sideways, only acts on a wall). Every 40 s, or when the host is over 60 m from the guest,
# the host is put back on its street spot (a teleport: freerun_metrics.py skips 2 s after it). The guest stands.
# Prints the host's position and z every reset so the run log shows the roofs reached.
param([Parameter(Mandatory)][string]$Repo, [Parameter(Mandatory)][string]$Out, [int]$RunSec = 300)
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
if ($ps.Count -ne 2) { "freerun_rig: no two copies in the world"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"freerun_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
function Pos($id) { $m = [regex]::Match("$(P $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)'); if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value, [double]$m.Groups[3].Value) } else { $null } }
function Top($id, $x, $y) { $m = [regex]::Match("$(P $id ground $x $y 30 --half 30 | Select-Object -Last 1)", 'ground z=([-\d.]+)'); if ($m.Success) { [double]$m.Groups[1].Value } else { $null } }
function Street($id, $cx, $cy, $rmin, $rmax) {
  foreach ($r in @($rmin, (($rmin + $rmax) / 2), $rmax)) {
    for ($k = 0; $k -lt 12; ++$k) {
      $a = $k * [math]::PI / 6; $x = $cx + $r * [math]::Cos($a); $y = $cy + $r * [math]::Sin($a)
      $z = Top $id $x $y
      if ($null -ne $z -and $z -lt 12) { return @($x, $y, ($z + 0.3)) }
    }
  }
  $null
}
$p0 = Pos $hostId
if (-not $p0 -or [math]::Abs($p0[0]) -gt 1500 -or $p0[0] -eq 0) { "freerun_rig: ABORT (not in Havana)"; Set-Content $stopFile 'freerun_rig abort: not Havana'; return }
$R0 = @(-137.06, -56.75)
$s0 = Street $hostId $R0[0] $R0[1] 40 55
if (-not $s0) { P $hostId teleport ($R0[0] + 45) $R0[1] 35 | Out-Null; Start-Sleep 1; $s0 = Street $hostId $R0[0] $R0[1] 40 55 }
if (-not $s0) { "freerun_rig: ABORT (no street spot)"; Set-Content $stopFile 'freerun_rig abort: no street'; return }
$g0 = @(($s0[0] + 6), $s0[1], $s0[2])
$gz = Top $guestId $g0[0] $g0[1]; if ($null -ne $gz -and $gz -lt 12) { $g0[2] = $gz + 0.3 } else { $g0 = $s0 }
"start: host ($([math]::Round($s0[0],1)), $([math]::Round($s0[1],1)), $([math]::Round($s0[2],1))), guest ($([math]::Round($g0[0],1)), $([math]::Round($g0[1],1)), $([math]::Round($g0[2],1)))"
P $hostId teleport $s0[0] $s0[1] $s0[2] | Select-Object -Last 1
P $guestId teleport $g0[0] $g0[1] $g0[2] --yaw 180 | Select-Object -Last 1
Start-Sleep 8
P $guestId frame --out "$Out`_guest_start.png" | Out-Null
$moves = @(
  @('pad', '--buttons', 'A', '--rt', '255', '--ly', '1', '--sec', '4'),
  @('climb', '0', '1', '--sec', '3'),
  @('pad', '--buttons', 'A', '--rt', '255', '--ly', '1', '--rx', '0.5', '--sec', '3'),
  @('pad', '--rt', '255', '--ly', '1', '--lx', '0.7', '--sec', '3'),
  @('climb', '0.8', '0.4', '--sec', '2'),
  @('stick', '0', '0', '--sec', '1'),
  @('pad', '--buttons', 'A', '--rt', '255', '--ly', '1', '--rx', '-0.6', '--sec', '4'),
  @('pad', '--buttons', 'A', '--rt', '255', '--ly', '1', '--sec', '3'),
  @('climb', '-0.8', '0.4', '--sec', '2'),
  @('pad', '--rt', '255', '--ly', '-1', '--sec', '2'))
$end = (Get-Date).AddSeconds($RunSec)
$i = 0; $shot = 0; $lastReset = Get-Date; $zmax = -1e9; $resets = 0
while ((Get-Date) -lt $end) {
  if (Test-Path $stopFile) { "freerun_rig: stop file seen"; break }
  $m = $moves[$i % $moves.Count]; $i++
  P $hostId @m | Out-Null
  if ($i % 5 -eq 0) {
    $hp = Pos $hostId
    if ($hp) {
      if ($hp[2] -gt $zmax) { $zmax = $hp[2] }
      $dg = [math]::Sqrt(($hp[0] - $g0[0]) * ($hp[0] - $g0[0]) + ($hp[1] - $g0[1]) * ($hp[1] - $g0[1]))
      if ($shot -lt 4 -and $hp[2] -gt $s0[2] + 4 -and $dg -lt 40) { $shot++; P $guestId frame --out "$Out`_guest_roof$shot.png" | Out-Null }
      if (((Get-Date) - $lastReset).TotalSeconds -ge 40 -or $dg -gt 60) {
        "  reset $($resets + 1) at $(Get-Date -Format HH:mm:ss): host was at ($([math]::Round($hp[0],1)), $([math]::Round($hp[1],1)), $([math]::Round($hp[2],1))), $([math]::Round($dg,1)) m from the guest"
        P $hostId teleport $s0[0] $s0[1] $s0[2] | Out-Null
        $resets++; $lastReset = Get-Date; Start-Sleep 2
      }
    }
  }
}
"freerun_rig: done, $i moves, $resets resets, host z max $([math]::Round($zmax,1)) (street $([math]::Round($s0[2],1))), $(Get-Date -Format HH:mm:ss)"

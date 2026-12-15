# S-pause choreography (run by S-pause.ps1 beside S-link): Havana street spot as freerun_rig, the guest 6 m beside the
# host. -Cycles times: the host stands 4 s (the guest's copy learns its idle anim), runs 3 s (RT + stick forward), and
# while still running taps BACK (the map; UNVERIFIED that BACK opens it: the judge checks the host's own [Pose] self gap),
# stays 8 s, frame from the guest at 4 s, then taps BACK and B (close), and is put back on its spot.
param([Parameter(Mandatory)][string]$Repo, [Parameter(Mandatory)][string]$Out, [int]$Cycles = 4)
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
if ($ps.Count -ne 2) { "pause_rig: no two copies in the world"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"pause_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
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
if (-not $p0 -or [math]::Abs($p0[0]) -gt 1500 -or $p0[0] -eq 0) { "pause_rig: ABORT (not in Havana)"; Set-Content $stopFile 'pause_rig abort: not Havana'; return }
$R0 = @(-137.06, -56.75)
$s0 = Street $hostId $R0[0] $R0[1] 40 55
if (-not $s0) { P $hostId teleport ($R0[0] + 45) $R0[1] 35 | Out-Null; Start-Sleep 1; $s0 = Street $hostId $R0[0] $R0[1] 40 55 }
if (-not $s0) { "pause_rig: ABORT (no street spot)"; Set-Content $stopFile 'pause_rig abort: no street'; return }
$g0 = @(($s0[0] + 6), $s0[1], $s0[2])
$gz = Top $guestId $g0[0] $g0[1]; if ($null -ne $gz -and $gz -lt 12) { $g0[2] = $gz + 0.3 } else { $g0 = $s0 }
"start: host ($([math]::Round($s0[0],1)), $([math]::Round($s0[1],1)), $([math]::Round($s0[2],1))), guest ($([math]::Round($g0[0],1)), $([math]::Round($g0[1],1)), $([math]::Round($g0[2],1)))"
P $hostId teleport $s0[0] $s0[1] $s0[2] | Select-Object -Last 1
P $guestId teleport $g0[0] $g0[1] $g0[2] --yaw 180 | Select-Object -Last 1
Start-Sleep 8
P $guestId frame --out "$Out`_guest_start.png" | Out-Null
$c = 0
while ($c -lt $Cycles) {
  if (Test-Path $stopFile) { "pause_rig: stop file seen"; break }
  $c++
  Start-Sleep 4
  "cycle $c run at $(Get-Date -Format HH:mm:ss.fff)"
  P $hostId pad --rt 255 --ly 1 --sec 3 | Out-Null
  P $hostId pad --rt 255 --ly 1 --sec 0.3 --buttons BACK | Out-Null
  "cycle $c map at $(Get-Date -Format HH:mm:ss.fff)"
  Start-Sleep 4
  P $guestId frame --out "$Out`_guest_pause$c.png" | Out-Null
  Start-Sleep 4
  P $hostId tap BACK --sec 0.2 | Out-Null; Start-Sleep 1
  P $hostId tap B --sec 0.2 | Out-Null; Start-Sleep 2
  "cycle $c closed at $(Get-Date -Format HH:mm:ss.fff)"
  P $hostId teleport $s0[0] $s0[1] $s0[2] | Out-Null
  Start-Sleep 3
}
"pause_rig: done, $c cycles, $(Get-Date -Format HH:mm:ss)"

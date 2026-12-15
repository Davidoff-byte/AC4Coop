# S-regroup choreography (beside S-link; written 2026-12-01 before its first run). Havana boot save, both on foot.
#   1-6  the host teleports to a street spot (top surface < 12 m) 35-60 m from its last one, 8 s, then the guest's window
#        gets focus and a real F6 key press (keybd_event, held 0.25 s), 6 s
#        (amendment 1, before run 2: the press is the DevTools pilot's regroup command, the key's own action; run 1 sent
#        real F6 presses that no copy saw: a hidden background rig cannot give a window the foreground)
#   7    the guest teleports to a street spot 35-60 m from the host, 8 s, then the host's window gets focus and F6, 6 s
# Prints "press <k> <who> at HH:mm:ss" per key press and "regroup_rig done".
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
if ($ps.Count -ne 2) { "regroup_rig: no two copies in the world"; Set-Content $stopFile "regroup_rig: no two copies"; return }
Start-Sleep 20
Add-Type -AssemblyName Microsoft.VisualBasic
Add-Type -Namespace RegroupRig -Name Keys -MemberDefinition '[DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, System.UIntPtr extra);'
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
function Focus($id) { try { [Microsoft.VisualBasic.Interaction]::AppActivate($id) } catch {} }
function Press($id) { $o = P $id regroup | Select-Object -Last 1; "  pilot $o" }   # amendment 1: the key's action through the DevTools pilot
function F6($id) { Focus $id; Start-Sleep -Milliseconds 700; [RegroupRig.Keys]::keybd_event(0x75, 0x40, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 250; [RegroupRig.Keys]::keybd_event(0x75, 0x40, 2, [UIntPtr]::Zero) }
function Pos($id) { $m = [regex]::Match("$(P $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)'); if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value, [double]$m.Groups[3].Value) } else { $null } }
function Top($id, $x, $y) { $m = [regex]::Match("$(P $id ground $x $y 30 --half 30 | Select-Object -Last 1)", 'ground z=([-\d.]+)'); if ($m.Success) { [double]$m.Groups[1].Value } else { $null } }
function Street($id, $cx, $cy, $rmin, $rmax, $avoid) {
  foreach ($r in @($rmin, (($rmin + $rmax) / 2), $rmax)) {
    for ($k = 0; $k -lt 12; ++$k) {
      $a = $k * [math]::PI / 6; $x = $cx + $r * [math]::Cos($a); $y = $cy + $r * [math]::Sin($a)
      if ($avoid -and [math]::Sqrt(($x - $avoid[0]) * ($x - $avoid[0]) + ($y - $avoid[1]) * ($y - $avoid[1])) -lt 30) { continue }
      $z = Top $id $x $y
      if ($null -ne $z -and $z -lt 12) { return @($x, $y, ($z + 0.3)) }
    }
  }
  $null
}
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"regroup_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
$p0 = Pos $hostId
if (-not $p0 -or [math]::Abs($p0[0]) -gt 1500 -or $p0[0] -eq 0) { "regroup_rig: ABORT (not in Havana)"; Set-Content $stopFile "regroup_rig abort: not Havana"; return }
$prev = $p0; $prev2 = $null
for ($k = 1; $k -le 6; ++$k) {
  $s = Street $hostId $prev[0] $prev[1] 35 60 $prev2
  if (-not $s) { "  no street spot for cycle $k"; continue }
  "  cycle $k host -> ($(($s | ForEach-Object { [math]::Round($_, 2) }) -join ', ')): $(P $hostId teleport $s[0] $s[1] $s[2] | Select-Object -Last 1)"
  Start-Sleep 8
  Press $guestId
  "press $k guest at $(Get-Date -Format HH:mm:ss)"
  Start-Sleep 6
  $g = Pos $guestId; $h = Pos $hostId
  if ($g -and $h) { "  cycle $k after: guest ($(($g | ForEach-Object { [math]::Round($_, 2) }) -join ', ')) host ($(($h | ForEach-Object { [math]::Round($_, 2) }) -join ', ')) planar $([math]::Round([math]::Sqrt(($g[0] - $h[0]) * ($g[0] - $h[0]) + ($g[1] - $h[1]) * ($g[1] - $h[1])), 2)) m" }
  $prev2 = $prev; $prev = $s
}
$h = Pos $hostId
$s = if ($h) { Street $guestId $h[0] $h[1] 35 60 $null } else { $null }
if ($s) {
  "  cycle 7 guest -> ($(($s | ForEach-Object { [math]::Round($_, 2) }) -join ', ')): $(P $guestId teleport $s[0] $s[1] $s[2] | Select-Object -Last 1)"
  Start-Sleep 8
  Press $hostId
  "press 7 host at $(Get-Date -Format HH:mm:ss)"
  Start-Sleep 6
  $g = Pos $guestId; $h = Pos $hostId
  if ($g -and $h) { "  cycle 7 after: guest ($(($g | ForEach-Object { [math]::Round($_, 2) }) -join ', ')) host ($(($h | ForEach-Object { [math]::Round($_, 2) }) -join ', ')) planar $([math]::Round([math]::Sqrt(($g[0] - $h[0]) * ($g[0] - $h[0]) + ($g[1] - $h[1]) * ($g[1] - $h[1])), 2)) m" }
} else { "  no street spot for cycle 7" }
Start-Sleep 6
"regroup_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "regroup_rig done"

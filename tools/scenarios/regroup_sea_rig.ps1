# S-regroup-sea choreography (beside S-link; written 2026-12-01 before its first run). Havana boot save.
#   0     both copies fast travel to the sea point (tools\sea_route.ps1), each arrives at its helm; "at sea host|guest"
#   W     60 s (each builds the other's ghost)
#   1-3   the host turns left 6 s (rounds 2, 3), raises sail one step (A; amendment 1, was full sail 75 s), sails 60 s, then the guest presses the regroup
#         action (DevTools pilot `regroup`: the key's own action), 20 s, the host lowers sail one step (B), 10 s
# Prints "at sea ...", "phase R at ... guestLogLine N hostLogLine M", "press <k> guest at HH:mm:ss" and writes the stop file.
param([Parameter(Mandatory)][string]$Repo)
$tools = Join-Path $Repo 'tools'
$pilot = Join-Path $tools 'pilot.py'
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
if ($ps.Count -ne 2) { "regroup_sea_rig: no two copies in the world"; Set-Content $stopFile "regroup_sea_rig: no two copies"; return }
Start-Sleep 15
$hostId = $ps[0].Id; $guestId = $ps[1].Id
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
function Pos($id) { $m = [regex]::Match("$(P $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)'); if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value) } else { $null } }
"regroup_sea_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in $hostId, $guestId) { P $id stick 0 0.3 --sec 0.4 | Out-Null; Start-Sleep 1 }
$route = @(& (Join-Path $tools 'sea_route.ps1') $hostId $guestId 2>&1); $route | ForEach-Object { "  route: $_" }
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) {
  $p = Pos $r[1]
  $sea = $p -and $p[0] -lt -4300 -and $p[0] -gt -5000 -and $p[1] -gt 2300 -and $p[1] -lt 2700
  "at sea $($r[0]): $(if ($sea) { 'yes' } else { 'no' }) pos=($($p -join ', '))"
}
"phase W at $(Get-Date -Format HH:mm:ss)"; Start-Sleep 60
"phase R at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
for ($k = 1; $k -le 3; ++$k) {
  if ($k -gt 1) { P $hostId stick -1 0 --sec 6 | Out-Null }
  P $hostId tap A --sec 0.15 | Out-Null   # amendment 1: one step (half sail), 60 s (run 1: full sail 75 s went 918 m, then 2.4 and 5 km)
  Start-Sleep 60
  $h = Pos $hostId; $g = Pos $guestId
  $d = if ($h -and $g) { [math]::Round([math]::Sqrt(($h[0] - $g[0]) * ($h[0] - $g[0]) + ($h[1] - $g[1]) * ($h[1] - $g[1])), 1) } else { -1 }
  "  round $k before: host ($($h -join ', ')) guest ($($g -join ', ')) planar $d m"
  "  pilot $(P $guestId regroup | Select-Object -Last 1)"
  "press $k guest at $(Get-Date -Format HH:mm:ss)"
  Start-Sleep 20
  $h = Pos $hostId; $g = Pos $guestId
  $d = if ($h -and $g) { [math]::Round([math]::Sqrt(($h[0] - $g[0]) * ($h[0] - $g[0]) + ($h[1] - $g[1]) * ($h[1] - $g[1])), 1) } else { -1 }
  "  round $k after 20 s: host ($($h -join ', ')) guest ($($g -join ', ')) planar $d m"
  P $hostId tap B --sec 0.15 | Out-Null   # one step down only (two B at a standstill released the wheel in S-sea-aboard runs 4, 6)
  Start-Sleep 10
}
"phase E at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Start-Sleep 3
"regroup_sea_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "regroup_sea_rig done"

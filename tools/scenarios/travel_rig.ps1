# S-travel choreography (beside S-link; written 2026-12-01 before its first run). Havana boot save, both copies in Havana.
#   F  the host fast-travels Havana -> the sea point through the world map (tools\sea_route.ps1, host only); 75 s
#   K  the guest's follow mode set to 1 (pilot), the host fast-travels sea -> Havana (pilot `travel go MainFastTravel_Havana`:
#      the hooked Travel); 70 s; the guest presses the regroup (pilot `regroup`: the key's action); 100 s
#   B  the guest's follow mode set to 2, the host fast-travels Havana -> sea (pilot goref, the entry F's host line names); 100 s
# Amendment 1 (before run 2): K moved before B and onto land (run 1 ran F, B, K with K at sea: the host's Jackdaw sailed
# 300 m off its fast-travel point before the guest arrived; docs/v2/evidence/travel-2026-12-01.md).
# Prints "in Havana ...", "phase X at ...", positions, and writes the stop file.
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
if ($ps.Count -ne 2) { "travel_rig: no two copies in the world"; Set-Content $stopFile "travel_rig: no two copies"; return }
Start-Sleep 15
$hostId = $ps[0].Id; $guestId = $ps[1].Id
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
function Pos($id) { $m = [regex]::Match("$(P $id status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)'); if ($m.Success) { @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value) } else { $null } }
function Both($tag) {
  $h = Pos $hostId; $g = Pos $guestId
  $d = if ($h -and $g) { [math]::Round([math]::Sqrt(($h[0] - $g[0]) * ($h[0] - $g[0]) + ($h[1] - $g[1]) * ($h[1] - $g[1])), 1) } else { -1 }
  "  $tag host ($($h -join ', ')) guest ($($g -join ', ')) planar $d m"
}
"travel_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) {
  $p = Pos $r[1]
  "in Havana $($r[0]): $(if ($p -and [math]::Abs($p[0]) -lt 600 -and [math]::Abs($p[1]) -lt 600) { 'yes' } else { 'no' }) pos=($($p -join ', '))"
}
"  pilot $(P $hostId travel list | Select-Object -Last 1)"
"phase F at $(Get-Date -Format HH:mm:ss)"
$route = @(& (Join-Path $tools 'sea_route.ps1') $hostId 2>&1); $route | ForEach-Object { "  route: $_" }
Start-Sleep 75
Both 'after F'
$hl = Join-Path $gd "phase1_log_$hostId.txt"
$m = Select-String -Path $hl -Pattern "\[Travel\] our fast travel to '([^']+)' ref ([0-9A-F]+) .* caller 014BAFF3" | Select-Object -First 1
$sea = if ($m) { $m.Matches[0].Groups[2].Value } else { '' }
"sea entry: '$(if ($m) { $m.Matches[0].Groups[1].Value })' ref $sea"
"  pilot $(P $guestId travel follow 1 | Select-Object -Last 1)"
"phase K at $(Get-Date -Format HH:mm:ss)"
"  pilot $(P $hostId travel go MainFastTravel_Havana | Select-Object -Last 1)"
Start-Sleep 70
Both 'before the press'
"  pilot $(P $guestId regroup | Select-Object -Last 1)"
"press K guest at $(Get-Date -Format HH:mm:ss)"
Start-Sleep 100
Both 'after K'
if ($sea) {
  "  pilot $(P $guestId travel follow 2 | Select-Object -Last 1)"
  "phase B at $(Get-Date -Format HH:mm:ss)"
  "  pilot $(P $hostId travel goref $sea | Select-Object -Last 1)"
  Start-Sleep 100
  Both 'after B'
} else { "phase B skipped: no map travel line on the host" }
"phase E at $(Get-Date -Format HH:mm:ss)"
Start-Sleep 3
"travel_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "travel_rig done"

# S-link (docs/v2/ARCHITECTURE.md s9): two copies on this PC hold the net v2 link. Runs S-boot (B1-B5: build named,
# hooks, in world, tick rate, alive and no crash), then judges its logs. PASS iff all of B1-B5 and:
#   L1 exactly one copy logs "[Net] host:" and the other "[Net] join:"
#   L2 the host logs "[Net] peer 1 joined", the joiner "[Net] peer 0 joined"
#   L3 0 "[Net] link down" lines on either copy (v1 baseline: ~2300 flaps per 10 min, W-P3-1)
#   L4 the joiner's "[Stats] net peer=0 ... offset=<us> ... sync=1" lines: |offset| p95 <= 2000 us. On one PC both copies
#      read the same QPC, so the true host-guest offset is 0 and |offset| is the clock error.
#   L5 reliable beats: each copy's final "[Stats] presence" has beatGaps=0 and beatsIn >= the other copy's beatsOut - 6
#   L6 every "[Stats] presence" line from the first one with live=1 on has recs > 0 (the STATE stream never stalls 5 s)
#   tools\scenarios\S-link.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini [-Minutes 10]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [int]$Minutes = 10,
  [string]$SaveFrom = '',
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path
$bootArgs = @{ Asi = $Asi; Ini = $Ini; Minutes = $Minutes; GameDir = $GameDir }
if ($SaveFrom) { $bootArgs.SaveFrom = $SaveFrom }
$boot = & (Join-Path $here 'S-boot.ps1') @bootArgs
$boot
$m = ($boot | Select-String '^copies: (\d+), (\d+)' | Select-Object -First 1)
if (-not $m) { 'S-link FAIL (no copies started)'; return }
$ids = @($m.Matches[0].Groups[1].Value, $m.Matches[0].Groups[2].Value)
$bootPass = [bool]($boot | Select-String '^S-boot PASS')
$log = @{}; foreach ($id in $ids) { $p = Join-Path $GameDir "phase1_log_$id.txt"; $log[$id] = if (Test-Path $p) { @(Get-Content $p) } else { @() } }
function Has($id, $pat) { [bool]($log[$id] | Select-String -Pattern $pat) }
$hostId = @($ids | Where-Object { Has $_ '\[Net\] host:' }); $joinId = @($ids | Where-Object { Has $_ '\[Net\] join:' })
$l1 = $hostId.Count -eq 1 -and $joinId.Count -eq 1
$r = [ordered]@{ L1 = $l1 }
if ($l1) {
  $h = $hostId[0]; $j = $joinId[0]
  $r.L2 = (Has $h '\[Net\] peer 1 joined') -and (Has $j '\[Net\] peer 0 joined')
  $downs = @($ids | ForEach-Object { @($log[$_] | Select-String '\[Net\] link down').Count })
  $r.L3 = ($downs | Measure-Object -Sum).Sum -eq 0
  $off = @($log[$j] | Select-String '\[Stats\] net peer=0 .* offset=(-?\d+) sync=1' | ForEach-Object { [math]::Abs([double]$_.Matches[0].Groups[1].Value) } | Sort-Object)
  $p95 = if ($off.Count) { $off[[math]::Min($off.Count - 1, [int][math]::Floor($off.Count * 0.95))] } else { [double]::PositiveInfinity }
  $r.L4 = $off.Count -ge 20 -and $p95 -le 2000
  $last = @{}; foreach ($id in $ids) { $last[$id] = $log[$id] | Select-String '\[Stats\] presence .*beatsOut=(\d+) beatsIn=(\d+) beatGaps=(\d+)' | Select-Object -Last 1 }
  $l5 = $true
  foreach ($pair in @(@($h, $j), @($j, $h))) {
    $me = $last[$pair[0]]; $other = $last[$pair[1]]
    if (-not $me -or -not $other) { $l5 = $false; continue }
    $in = [int]$me.Matches[0].Groups[2].Value; $gaps = [int]$me.Matches[0].Groups[3].Value; $outOther = [int]$other.Matches[0].Groups[1].Value
    if ($gaps -ne 0 -or $in -lt $outOther - 6) { $l5 = $false }
  }
  $r.L5 = $l5
  $l6 = $true; $stall = @()
  foreach ($id in $ids) {
    $on = $false
    foreach ($ln in ($log[$id] | Select-String '\[Stats\] presence recs=(\d+) .* live=(\d+)')) {
      if ([int]$ln.Matches[0].Groups[2].Value -ge 1) { $on = $true }
      if ($on -and [int]$ln.Matches[0].Groups[1].Value -eq 0) { $l6 = $false; $stall += "$id@$($ln.Line.Trim().Split(' ')[0])" }
    }
  }
  $r.L6 = $l6
  "host $h join $j : downs $($downs -join '/'), clock |offset| n $($off.Count) p95 $p95 us max $(if ($off.Count) { $off[-1] }), stalls $($stall -join ',')"
  foreach ($id in $ids) { "$id last presence: $(if ($last[$id]) { $last[$id].Line.Trim() })" }
}
$pass = $bootPass -and -not ($r.Values -contains $false)
"S-link L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
"S-link " + $(if ($pass) { 'PASS' } else { 'FAIL' })

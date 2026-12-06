# S-three (docs/v2/design/n-players.md s5): three copies on this PC, one host and two guests ([Coop] Players=3, manual
# mode: the first copy hosts, the other two join it), hold the link and each sees both partners' bodies. Pre-registered
# 2026-12-01 before its first run (docs/v2/evidence/npeers-2026-12-01.md). Runs S-boot -Copies 3 (B1-B5 on every copy:
# build named, hooks, in world, tick rate, alive and no crash), then judges the three logs. PASS iff S-boot PASS and:
#   T1 exactly one copy logs "[Net] host:" with "up to 3 players", the other two "[Net] join:"
#   T2 membership: the host logs "[Net] peer 1 joined" and "[Net] peer 2 joined"; each joiner logs "[Net] peer 0 joined"
#      (its self id from that line) and "[Net] peer <the other joiner's id> joined" (through the host's roster)
#   T3 0 recovered link drops on any copy for any peer, relayed ones included (S-link L3's rule)
#   T4 the relay ran: the host's last "[Stats] net relay" has fwdRecords > 0 and fwdEvents > 0; each joiner's last one has
#      rosterRx > 0; badRoute = 0 on all three
#   T5 bodies: on every copy, for each of its two partners' ids p: "[Avatar] puppet of peer p spawned", and the last
#      "[Stats] avatar peer=p" line has world=1 and a puppet (not 00000000)
#   T6 reliable beats: each copy's last "[Stats] presence" has beatGaps=0 and beatsIn >= (the sum of the other two copies'
#      last beatsOut) - 12 (S-link L5's 6 in flight per partner)
#   T7 clock: each joiner's "[Stats] net peer=0 ... offset=<us> sync=1" lines: n >= 20 and |offset| p95 <= 2000 us
# Not an oracle, recorded: the copies' private memory and the free physical memory every 30 s.
#   tools\scenarios\S-three.ps1 -Asi bin\v2\npeers\AC4Coop.asi -Ini v2\AC4Coop.ini [-Minutes 10] [-SaveFrom <dir>]
# -Players 4 (2026-12-06, before its first run; docs/v2/evidence/npeers-2026-12-01.md "Four copies"): four copies, the
# same checks generalised to N = 4: T1 "up to 4 players" and three joiners; T2 the host logs peers 1..3 joined, each
# joiner peer 0 and every other joiner's id; T5 each copy sees all three partners; T6 beatsIn >= the sum of the other
# three copies' beatsOut - 18 (6 in flight per partner); T3, T4, T7 per joiner as for three.
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [ValidateRange(3, 4)][int]$Players = 3,
  [int]$Minutes = 10,
  [string]$SaveFrom = '',
  [string[]]$Set = @(),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path
$memCsv = Join-Path $env:TEMP 's_three_mem.csv'
Remove-Item $memCsv -Force -ErrorAction SilentlyContinue
$sampler = 'for ($i = 0; $i -lt ' + (($Minutes + 8) * 2) + '; $i++) { $os = Get-CimInstance Win32_OperatingSystem; ' +
  '$p = @(Get-Process AC4BFSP -ErrorAction SilentlyContinue); ' +
  '$line = "{0:s},{1},{2},{3}" -f (Get-Date), [int]($os.FreePhysicalMemory / 1024), $p.Count, (($p | ForEach-Object { "$($_.Id):$([int]($_.PrivateMemorySize64 / 1MB))" }) -join " "); ' +
  'Add-Content -Path "' + $memCsv + '" -Value $line; Start-Sleep 30 }'
# -EncodedCommand: Start-Process joins its arguments unquoted, and the command line parser would strip the quotes inside
$mem = Start-Process powershell -ArgumentList @('-NoProfile', '-EncodedCommand', [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($sampler))) -WindowStyle Hidden -PassThru
$bootArgs = @{ Asi = $Asi; Ini = $Ini; Minutes = $Minutes; GameDir = $GameDir; Copies = $Players; Set = @("Coop.Players=$Players") + $Set }
if ($SaveFrom) { $bootArgs.SaveFrom = $SaveFrom }
try { $boot = & (Join-Path $here 'S-boot.ps1') @bootArgs } finally { if ($mem) { $mem | Stop-Process -Force -ErrorAction SilentlyContinue } }
$boot
$m = ($boot | Select-String ('^copies: ' + ((@('(\d+)') * $Players) -join ', ')) | Select-Object -First 1)
if (-not $m) { "S-three FAIL ($Players copies not started)"; return }
$ids = @(1..$Players | ForEach-Object { $m.Matches[0].Groups[$_].Value })
$bootPass = [bool]($boot | Select-String '^S-boot PASS')
$log = @{}; foreach ($id in $ids) { $p = Join-Path $GameDir "phase1_log_$id.txt"; $log[$id] = if (Test-Path $p) { @(Get-Content $p) } else { @() } }
function Has($id, $pat) { [bool]($log[$id] | Select-String -Pattern $pat) }
function Recovered($lines) {
  $pending = @{}; $n = 0
  foreach ($x in ($lines | Select-String '\[Net\] link (down|up) peer (\d+)')) {
    $peer = $x.Matches[0].Groups[2].Value
    if ($x.Matches[0].Groups[1].Value -eq 'down') { $pending[$peer] = $true } elseif ($pending[$peer]) { $n++; $pending[$peer] = $false }
  }
  $n
}
function LastRelay($id) { $log[$id] | Select-String '\[Stats\] net relay host=(\d) .*fwdRecords=(\d+) fwdEvents=(\d+) .*badRoute=(\d+) .*rosterRx=(\d+) ' | Select-Object -Last 1 }
$r = [ordered]@{}
$hostId = @($ids | Where-Object { Has $_ "\[Net\] host:.*up to $Players players" }); $joinIds = @($ids | Where-Object { Has $_ '\[Net\] join:' })
$r.T1 = $hostId.Count -eq 1 -and $joinIds.Count -eq $Players - 1
$self = @{}
if ($r.T1) {
  $h = $hostId[0]; $self[$h] = '0'
  foreach ($j in $joinIds) { $x = $log[$j] | Select-String '\[Net\] peer 0 joined \(session \w+, self (\d+)\)' | Select-Object -First 1; $self[$j] = if ($x) { $x.Matches[0].Groups[1].Value } else { '?' } }
  $t2 = $true; foreach ($k in 1..($Players - 1)) { $t2 = $t2 -and (Has $h "\[Net\] peer $k joined") }
  foreach ($j in $joinIds) {
    $t2 = $t2 -and $self[$j] -ne '?' -and (Has $j '\[Net\] peer 0 joined')
    foreach ($other in @($joinIds | Where-Object { $_ -ne $j })) { $t2 = $t2 -and (Has $j "\[Net\] peer $($self[$other]) joined") }
  }
  $r.T2 = $t2
  $downs = @($ids | ForEach-Object { Recovered $log[$_] })
  $r.T3 = ($downs | Measure-Object -Sum).Sum -eq 0
  $t4 = $true; $relayText = @()
  foreach ($id in $ids) {
    $x = LastRelay $id
    if (-not $x) { $t4 = $false; $relayText += "$id none"; continue }
    $g = $x.Matches[0].Groups
    $relayText += "$id rec=$($g[2].Value) ev=$($g[3].Value) bad=$($g[4].Value) rosterRx=$($g[5].Value)"
    if ([int]$g[4].Value -ne 0) { $t4 = $false }
    if ($id -eq $h -and ([long]$g[2].Value -le 0 -or [long]$g[3].Value -le 0)) { $t4 = $false }
    if ($id -ne $h -and [long]$g[5].Value -le 0) { $t4 = $false }
  }
  $r.T4 = $t4
  $t5 = $true; $bodyText = @()
  foreach ($id in $ids) {
    foreach ($o in ($ids | Where-Object { $_ -ne $id })) {
      $p = $self[$o]
      $spawned = Has $id "\[Avatar\] puppet of peer $p spawned"
      $last = $log[$id] | Select-String "\[Stats\] avatar peer=$p .* world=(\d) puppet=([0-9A-Fa-f]+) " | Select-Object -Last 1
      $ok = $spawned -and $last -and $last.Matches[0].Groups[1].Value -eq '1' -and $last.Matches[0].Groups[2].Value -notmatch '^0+$'
      $bodyText += "$id sees peer ${p}: spawned=$spawned last=$(if ($last) { "world=$($last.Matches[0].Groups[1].Value) puppet=$($last.Matches[0].Groups[2].Value)" } else { 'none' })"
      if (-not $ok) { $t5 = $false }
    }
  }
  $r.T5 = $t5
  $pres = @{}; foreach ($id in $ids) { $pres[$id] = $log[$id] | Select-String '\[Stats\] presence .*beatsOut=(\d+) beatsIn=(\d+) beatGaps=(\d+)' | Select-Object -Last 1 }
  $t6 = $true
  foreach ($id in $ids) {
    $me = $pres[$id]; if (-not $me) { $t6 = $false; continue }
    $outOthers = 0; foreach ($o in ($ids | Where-Object { $_ -ne $id })) { if ($pres[$o]) { $outOthers += [int]$pres[$o].Matches[0].Groups[1].Value } else { $t6 = $false } }
    if ([int]$me.Matches[0].Groups[3].Value -ne 0 -or [int]$me.Matches[0].Groups[2].Value -lt $outOthers - 6 * ($Players - 1)) { $t6 = $false }
  }
  $r.T6 = $t6
  $t7 = $true; $clockText = @()
  foreach ($j in $joinIds) {
    $off = @($log[$j] | Select-String '\[Stats\] net peer=0 .* offset=(-?\d+) sync=1' | ForEach-Object { [math]::Abs([double]$_.Matches[0].Groups[1].Value) } | Sort-Object)
    $p95 = if ($off.Count) { $off[[math]::Min($off.Count - 1, [int][math]::Floor($off.Count * 0.95))] } else { [double]::PositiveInfinity }
    $clockText += "$j n $($off.Count) p95 $p95 us"
    if ($off.Count -lt 20 -or $p95 -gt 2000) { $t7 = $false }
  }
  $r.T7 = $t7
  "host $h (self 0), joiners $(($joinIds | ForEach-Object { "$_ (self $($self[$_]))" }) -join ', ') : recovered downs $($downs -join '/')"
  "relay: $($relayText -join '; ')"
  "bodies: $($bodyText -join '; ')"
  "clock: $($clockText -join '; ')"
  foreach ($id in $ids) { "$id last presence: $(if ($pres[$id]) { $pres[$id].Line.Trim() })" }
}
if (Test-Path $memCsv) {
  $rows = @(Get-Content $memCsv)
  $minFree = ($rows | ForEach-Object { [int]($_.Split(',')[1]) } | Measure-Object -Minimum).Minimum
  $maxCopy = ($rows | ForEach-Object { ($_.Split(',')[3] -split ' ') | Where-Object { $_ } | ForEach-Object { [int]($_.Split(':')[1]) } } | Measure-Object -Maximum).Maximum
  $maxSum = ($rows | ForEach-Object { (($_.Split(',')[3] -split ' ') | Where-Object { $_ } | ForEach-Object { [int]($_.Split(':')[1]) } | Measure-Object -Sum).Sum } | Measure-Object -Maximum).Maximum
  "memory: $($rows.Count) samples; copies' private MB max per copy $maxCopy, max total $maxSum; free physical MB min $minFree ($memCsv)"
}
$pass = $bootPass -and $r.Count -eq 7 -and -not ($r.Values -contains $false)
"S-three T: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
"S-three " + $(if ($pass) { 'PASS' } else { 'FAIL' })

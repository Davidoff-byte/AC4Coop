# S-handover (docs/v2/design/coop-model.md 3B, R-own-2/3): guard ownership moves between the players by distance with no
# moment where two machines run one guard. Runs S-link with Coop.Avatar=1, Coop.Guards=2, Coop.GuardKeyBind=1 from the
# Havana boot save beside handover_rig.ps1 (phases A both at a soldier group, B host 70 m away, C swapped, D both back),
# then judges the marks and tools\own_overlap.py over both logs. Pre-registered 2026-11-29, before the first run:
#   V  context valid: at mark A the guest has owner40 + replica40 >= 3 (keyed guards around the group); else INVALID
#   H1 to the guest: at mark B the guest's owner40 >= 0.8 x (owner40 + replica40)
#   H2 back to the host: at mark C the host's owner40 >= 0.8 x (owner40 + replica40)
#   H3 one simulator: own_overlap.py finds 0 keys with both copies owner at once; untakenReplica = 0 at every mark (both)
#   H4 no flapping: own_overlap.py max role changes per key <= 6 on each copy (3 moves x 2 edges)
#   H5 replicas driven: driven >= 1 on the guest at marks A and C and on the host at mark B
#   H6 hand-over step: stepsOver1m <= 5 % of steps at the last mark of each copy (where its replica body was vs the old
#      owner's last stream, at the moment it became owner)
#   L  S-link PASS (link, clock, no crash: S-boot B5)
#   tools\scenarios\S-handover.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save dir>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 9,
  [string]$Out = $(Join-Path $env:TEMP 'shandover'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'handover_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set @('Coop.Avatar=1', 'Coop.Guards=2', 'Coop.GuardKeyBind=1')
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-handover FAIL (no S-link roles)'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$ov = @(& py -3.14 (Join-Path $tools 'own_overlap.py') $lh $lj); $ovRc = $LASTEXITCODE
$ov
function Field($line, $name) { $x = [regex]::Match("$line", "\b$name=(\d+)"); if ($x.Success) { [int]$x.Groups[1].Value } else { -1 } }
function Mk($phase, $who) { $rigOut | Where-Object { $_ -like "mark $phase ${who}:*" } | Select-Object -Last 1 }
function OwnShare($line) { $o = Field $line 'owner40'; $r = Field $line 'replica40'; if ($o + $r -gt 0) { $o / ($o + $r) } else { -1 } }
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$aG = Mk 'A' 'guest'
$r.V = ((Field $aG 'owner40') + (Field $aG 'replica40')) -ge 3
$r.H1 = (OwnShare (Mk 'B' 'guest')) -ge 0.8
$r.H2 = (OwnShare (Mk 'C' 'host')) -ge 0.8
$untaken = @(foreach ($p in 'A', 'B', 'C', 'D') { foreach ($w in 'host', 'guest') { Field (Mk $p $w) 'untakenReplica' } })
$r.H3 = $ovRc -eq 0 -and -not ($untaken | Where-Object { $_ -ne 0 })
$mx = [regex]::Match("$($ov | Select-String 'max per key')", 'max per key host (\d+), guest (\d+)')
$r.H4 = $mx.Success -and [int]$mx.Groups[1].Value -le 6 -and [int]$mx.Groups[2].Value -le 6
$r.H5 = (Field (Mk 'A' 'guest') 'driven') -ge 1 -and (Field (Mk 'C' 'guest') 'driven') -ge 1 -and (Field (Mk 'B' 'host') 'driven') -ge 1
$h6 = $true
foreach ($w in 'host', 'guest') { $l = Mk 'D' $w; $s = Field $l 'steps'; $o = Field $l 'stepsOver1m'; if ($s -lt 1 -or $o -gt [math]::Floor(0.05 * $s)) { $h6 = $false } }
$r.H6 = $h6
"S-handover untakenReplica per mark (A..D host,guest): $($untaken -join ',')"
"S-handover L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L) { 'FAIL' } elseif (-not $r.V) { 'INVALID (no keyed guards around the group)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-handover " + $verdict

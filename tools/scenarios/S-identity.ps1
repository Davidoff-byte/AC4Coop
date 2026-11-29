# S-identity (docs/v2/design/coop-model.md 3A, R-own-1): the same guard has the same id on both copies, and no guard
# exists only on the guest. Runs S-link with Coop.Avatar=1, Coop.Guards=1, Coop.GuardKeyBind=1 beside identity_rig.ps1
# (both players together where guards are, then a 60 s hold marked every 15 s), and judges the guest's five
# "[Stats] identity guest" marks. Land guards = host guards within 40 m of the guest's player, minus ship crews (kind 4,
# phase 5). Pre-registered 2026-11-29, before the first run:
#   V  context valid: sum over the marks of (near40 - crew40) >= 10; else INVALID (no land guards around), not FAIL
#   I1 identity: sum keyBound40 / sum keyed40 >= 0.98 (a keyed host guard finds the guest's body of the same spawn key)
#   I2 coverage: sum keyed40 / sum (near40 - crew40) >= 0.90 (land guards carry a static spawn key)
#   I3 no doubles: (extra40 - extraCrew40) = 0 in every mark (no unbound land fighter of the guest's own within 40 m)
#   I4 no wrong key: keyWrong40 = 0 in every mark
#   L  S-link PASS (link, clock, no crash: S-boot B5)
# Result: dock PASS (run 1); Havana FAIL (runs 2-4): blob spawn specs differ between copies, so a key alone is no id.
# -Pairing judges the replacement design instead (identity = the host's NetId; the guest pairs a local body by exact key,
# else a key one cell away, else same class within 40 m among bodies no copy's key claims). Pre-registered 2026-11-29,
# before its first run; V, I4 and L as above, plus:
#   P1 paired: sum bound40 / sum (near40 - crew40) >= 0.95
#   P2 no doubles: sum over the marks of (extra40 - extraCrew40) <= 1 (one fresh spawn not yet paired)
#   tools\scenarios\S-identity.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini [-SaveFrom <Havana save dir>] [-Pairing]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [int]$Minutes = 9,
  [string]$SaveFrom = '',
  [switch]$Pairing,
  [string]$Out = $(Join-Path $env:TEMP 'sidentity'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'identity_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$linkArgs = @{ Asi = $Asi; Ini = $Ini; Minutes = $Minutes; GameDir = $GameDir }; if ($SaveFrom) { $linkArgs.SaveFrom = $SaveFrom }
$link = & (Join-Path $here 'S-link.ps1') @linkArgs -Set (Add-OldDefaults @('Coop.Avatar=1', 'Coop.Guards=1', 'Coop.GuardKeyBind=1'))
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
function Field($line, $name) { $m = [regex]::Match("$line", "\b$name=(\d+)"); if ($m.Success) { [int]$m.Groups[1].Value } else { -1 } }
$marks = @($rigOut | Where-Object { $_ -match '^mark t\d+ guest: \[Stats\] identity guest' })
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$land = 0; $keyed = 0; $kb = 0; $i3 = $marks.Count -ge 5; $i4 = $marks.Count -ge 5
foreach ($m in $marks) {
  $land += (Field $m 'near40') - (Field $m 'crew40'); $keyed += Field $m 'keyed40'; $kb += Field $m 'keyBound40'
  if ((Field $m 'extra40') - (Field $m 'extraCrew40') -ne 0) { $i3 = $false }
  if ((Field $m 'keyWrong40') -ne 0) { $i4 = $false }
}
$r.V = $marks.Count -ge 5 -and $land -ge 10
$r.I1 = $keyed -gt 0 -and ($kb / $keyed) -ge 0.98
$r.I2 = $land -gt 0 -and ($keyed / $land) -ge 0.90
$r.I3 = $i3
$r.I4 = $i4
"S-identity sums over $($marks.Count) marks: land $land, keyed $keyed, keyBound $kb" +
  $(if ($keyed) { " (I1 $([math]::Round(100.0 * $kb / $keyed, 1)) %)" }) + $(if ($land) { " (I2 $([math]::Round(100.0 * $keyed / $land, 1)) %)" })
"S-identity L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L) { 'FAIL' } elseif (-not $r.V) { 'INVALID (no land guards around the guest)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-identity " + $verdict
if ($Pairing) {
  $bound = 0; $extra = 0; $kinds = @{ key = 0; near = 0; pos = 0 }
  foreach ($m in $marks) {
    $bound += Field $m 'bound40'; $extra += (Field $m 'extra40') - (Field $m 'extraCrew40')
    $kinds.key += Field $m 'keyBound40'; $kinds.near += Field $m 'nearBound40'; $kinds.pos += Field $m 'posBound40'
  }
  $p = [ordered]@{ L = $r.L; V = $r.V; I4 = $r.I4; P1 = $land -gt 0 -and ($bound / $land) -ge 0.95; P2 = $extra -le 1 }
  "S-pairing sums: land $land, paired $bound$(if ($land) { " ($([math]::Round(100.0 * $bound / $land, 1)) %)" }) by exact key $($kinds.key), near key $($kinds.near), position $($kinds.pos); unpaired guest fighters $extra"
  "S-pairing L: " + (($p.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
  "S-pairing " + $(if (-not $p.L) { 'FAIL' } elseif (-not $p.V) { 'INVALID (no land guards around the guest)' } elseif ($p.Values -contains $false) { 'FAIL' } else { 'PASS' })
}

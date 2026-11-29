# S-foot (docs/v2/ARCHITECTURE.md s9, phase 2): two copies, the puppet on ([Coop] Avatar=2), both players on the Dry
# Tortuga fort dock (foot_rig.ps1), the host walked by the pilot. Runs S-link (B1-B5, L1-L6) with -Set Coop.Avatar=2,
# then tools\foot_metrics.py on both logs. PASS iff S-link passes and:
#   F1 alias kept on foot (contexts other than 25) >= 92 % on both copies: the puppet still plays the alias we set, one
#      frame later (stricter than v1's match right after the write; v1 carry=2: 92-97 %, brain-s0:701-726)
#   F2 no crash context, no dump (in S-boot B5), puppets spawned on both copies and never despawned while both live
# Reported, no bar yet (v1 never measured them): puppet reconstruction / drive / lag error p50/p95; frames from the guest.
#   tools\scenarios\S-foot.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini [-Minutes 10]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [int]$Minutes = 10,
  [string]$Out = $(Join-Path $env:TEMP 'sfoot'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'foot_rig.ps1')`"", '-Repo', "`"$repo`"", '-Out', "`"$Out`"", '-WalkSec', ([math]::Max(120, $Minutes * 60 - 280))) -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -Set (Add-OldDefaults 'Coop.Avatar=2')
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
Get-Content $rigLog -ErrorAction SilentlyContinue
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-foot FAIL (no S-link roles)'; return }
$h = $m.Matches[0].Groups[1].Value; $j = $m.Matches[0].Groups[2].Value
$la = Join-Path $GameDir "phase1_log_$h.txt"; $lb = Join-Path $GameDir "phase1_log_$j.txt"
$metrics = & py -3.14 (Join-Path $tools 'foot_metrics.py') $la $lb
$metrics
$r = [ordered]@{ Link = [bool]($link | Select-String '^S-link PASS') }
$ok = $true
foreach ($l in ($metrics | Select-String 'alias match .*kept (\d+)/(\d+) =')) {
  $s = [int]$l.Matches[0].Groups[2].Value
  if ($s -lt 100 -or (100.0 * [int]$l.Matches[0].Groups[1].Value / $s) -lt 92) { $ok = $false }
}
$r.F1 = $ok -and @($metrics | Select-String 'alias match').Count -eq 2
$spawn = @($h, $j | ForEach-Object { $t = Get-Content (Join-Path $GameDir "phase1_log_$_.txt"); [bool]($t | Select-String 'puppet of peer \d+ spawned') -and -not ($t | Select-String 'puppet of peer \d+ removed \(other world\)') })
$r.F2 = -not ($spawn -contains $false)
"S-foot L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
"S-foot " + $(if ($r.Values -contains $false) { 'FAIL' } else { 'PASS' })

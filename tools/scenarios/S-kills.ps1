# S-kills (docs/v2/design/phase3-combat.md 3b): kills both ways. Runs S-link with Coop.Guards=1 and kill_rig.ps1 (host
# lifehits 4 pirates, the guest 3), then judges the logs. PASS iff S-link passes and, from the final [Stats] lines:
#   K1 host kills mirrored: the guest received every kill the host saw (killsRx >= host killed) and every one it could
#      apply succeeded (killsFailed = 0, killsOk >= host kills of guards bound on the guest)
#   K2 guest kills applied: every guest hit on a bound copy was blocked locally and became a host kill
#      (host dmgKills = the rig's "guest hits on bound copies", >= 1)
#   K3 no crash (S-boot B5)
#   tools\scenarios\S-kills.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini [-Minutes 8]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [int]$Minutes = 8,
  [string[]]$Extra = @(),
  [switch]$Current,
  [string]$SaveFrom = '',
  [string]$Out = $(Join-Path $env:TEMP 'skills'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'kill_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $(if ($Current) { [string[]](@('Coop.Guards=1') + $Extra) } else { Add-OldDefaults (@('Coop.Guards=1') + $Extra) })
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-kills FAIL (no S-link roles)'; return }
$h = $m.Matches[0].Groups[1].Value; $j = $m.Matches[0].Groups[2].Value
$hs = Get-Content (Join-Path $GameDir "phase1_log_$h.txt") | Select-String '\[Stats\] guards host .*killed=(\d+) dmgApplied=(\d+) dmgKills=(\d+) dmgUnresolved=(\d+)' | Select-Object -Last 1
$gs = Get-Content (Join-Path $GameDir "phase1_log_$j.txt") | Select-String '\[Stats\] guards guest .*killsRx=(\d+) killsOk=(\d+) killsFailed=(\d+) blocked=(\d+) dmgTx=(\d+)' | Select-Object -Last 1
"host:  $(if ($hs) { $hs.Line.Substring($hs.Line.IndexOf('[Stats]')) })"
"guest: $(if ($gs) { $gs.Line.Substring($gs.Line.IndexOf('[Stats]')) })"
$guestHits = 0; $x = $rigOut | Select-String 'guest hits on bound copies (\d+)'; if ($x) { $guestHits = [int]$x.Matches[0].Groups[1].Value }
$r = [ordered]@{ Link = [bool]($link | Select-String '^S-link PASS') }
if ($hs -and $gs) {
  $killed = [int]$hs.Matches[0].Groups[1].Value; $dmgKills = [int]$hs.Matches[0].Groups[3].Value
  $rx = [int]$gs.Matches[0].Groups[1].Value; $ok = [int]$gs.Matches[0].Groups[2].Value; $fail = [int]$gs.Matches[0].Groups[3].Value
  $r.K1 = $killed -ge 1 -and $rx -ge $killed -and $fail -eq 0 -and $ok -ge 1
  $r.K2 = $guestHits -ge 1 -and $dmgKills -eq $guestHits
} else { $r.K1 = $false; $r.K2 = $false }
"S-kills L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
"S-kills " + $(if ($r.Values -contains $false) { 'FAIL' } else { 'PASS' })

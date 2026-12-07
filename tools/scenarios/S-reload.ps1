# S-reload (tick.h WorldGen, 2026-11-29): a checkpoint reload on either copy. S-combat runs 2-7 showed the engine frees
# every body when it reloads after the player's death, the other player's body included, and v2 kept driving a freed
# pointer (the "freeze"). Runs S-link with Coop.Avatar=2 and Coop.Guards=1 beside reload_rig.ps1 (the host's player
# falls 150 m, then the guest's), then judges each copy's log. Pre-registered before the first run:
#   V  context valid, per copy: its log has a second "[Tick] left world" (the first one is the boot's), i.e. the fall
#      reloaded the world. Without it that copy's checks are INVALID, not FAIL.
#   A  the other player's body comes back, per copy: after that second "left world", "[Avatar] puppet of peer N
#      forgotten" and then "[Avatar] puppet of peer N spawned"; and over the last six "[Stats] avatar peer=N" lines
#      (30 s) the puppet is set and its applies rise (last > first): its own update runs again
#   G  guards survive it, per copy: "[Guards] the world was reloaded" after that "left world"; at the end the host's
#      "[Stats] guards host" has live >= 1 and the guest's "[Stats] guards guest" has bound >= 1 and applies >= 1
#   L  S-link PASS (link, clock, no crash: S-boot B5)
#   tools\scenarios\S-reload.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini [-Minutes 9]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [string[]]$Extra = @(),   # added 2026-12-07 (infrastructure, oracle unchanged): more ini keys, e.g. Coop.MissionObserve=1
  [int]$Minutes = 9,
  [string]$Out = $(Join-Path $env:TEMP 'sreload'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'reload_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -Set ((Add-OldDefaults @('Coop.Avatar=2', 'Coop.Guards=1')) + $Extra)
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
@(Get-Content $rigLog -ErrorAction SilentlyContinue)
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-reload FAIL (no S-link roles)'; return }
$h = $m.Matches[0].Groups[1].Value; $j = $m.Matches[0].Groups[2].Value
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$invalid = @()
foreach ($side in @(@('host', $h, 1), @('guest', $j, 0))) {
  $name = $side[0]; $peer = $side[2]
  $log = @(Get-Content (Join-Path $GameDir "phase1_log_$($side[1]).txt"))
  $left = @(for ($i = 0; $i -lt $log.Count; ++$i) { if ($log[$i] -like '*`[Tick`] left world*') { $i } })
  if ($left.Count -lt 2) { $invalid += $name; "$name : V false (left world x$($left.Count))"; continue }
  $at = $left[1]
  $after = $log[$at..($log.Count - 1)]
  $fi = -1; $si = -1
  for ($i = 0; $i -lt $after.Count; ++$i) {
    if ($fi -lt 0 -and $after[$i] -like "*puppet of peer $peer forgotten*") { $fi = $i }
    if ($fi -ge 0 -and $after[$i] -like "*puppet of peer $peer spawned*") { $si = $i; break }
  }
  $st = @($log | Select-String "\[Stats\] avatar peer=$peer .*puppet=([0-9A-Fa-f]+) .*applies=(\d+)" | Select-Object -Last 6)
  $rise = $st.Count -eq 6 -and $st[5].Matches[0].Groups[1].Value -ne '00000000' -and [int]$st[5].Matches[0].Groups[2].Value -gt [int]$st[0].Matches[0].Groups[2].Value
  $r["A_$name"] = $fi -ge 0 -and $si -gt $fi -and $rise
  "$name : reload at log line $at; forgotten +$fi, spawned +$si; applies over the last 30 s $(($st | ForEach-Object { $_.Matches[0].Groups[2].Value }) -join ',')"
  $gr = [bool]($after | Select-String -SimpleMatch '[Guards] the world was reloaded')
  if ($name -eq 'host') {
    $g = $log | Select-String '\[Stats\] guards host live=(\d+)' | Select-Object -Last 1
    $r["G_$name"] = $gr -and $g -and [int]$g.Matches[0].Groups[1].Value -ge 1
  } else {
    $g = $log | Select-String '\[Stats\] guards guest known=\d+ bound=(\d+) .*applies=(\d+)' | Select-Object -Last 1
    $r["G_$name"] = $gr -and $g -and [int]$g.Matches[0].Groups[1].Value -ge 1 -and [int]$g.Matches[0].Groups[2].Value -ge 1
  }
  "$name : guards reload logged $gr; last: $(if ($g) { $g.Line.Substring($g.Line.IndexOf('[Stats]')) })"
}
"S-reload L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L) { 'FAIL' } elseif ($r.Values -contains $false) { 'FAIL' } elseif ($invalid.Count) { "INVALID (no reload on: $($invalid -join ', '))" } else { 'PASS' }
"S-reload " + $verdict

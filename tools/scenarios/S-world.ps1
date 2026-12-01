# S-world (phase 6, [Coop] WorldTime: the guest's time of day follows the host's). Pre-registered 2026-12-01, before its
# first run. S-link from the Havana boot save, 8 min, with Coop.WorldTime=1 and Dev.WorldTimeJumpSec=30 (the host's clock
# jumps 3 h every 30 s once linked); no inputs. Judged with tools\worldtime_judge.py on both whole logs:
#   T1  follow: every host jump after the guest's first host value is taken on the guest within 3 s ("[ToD] apply" ok 1,
#       the host value and the read-back both within 0.05 h of the jump target), and there are >= 3
#   T2  hold: on >= 95 % of >= 20 guest "[Stats] worldtime" lines (rx > 0) outside 3 s after a jump, |d| <= 0.05 h
#   C   0 crash contexts;  L  S-link PASS with the L6 reload exception
#   tools\scenarios\S-world.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 8,
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here
$set = @('Coop.WorldTime=1', 'Dev.WorldTimeJumpSec=30')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
$link | Select-Object -Last 6
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-world FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[ToD\] on' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$j = @(& py -3.14 (Join-Path $tools 'worldtime_judge.py') $lh $lj)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'T1', 'T2') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-world L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
"S-world " + $(if ($falses) { 'FAIL' } else { 'PASS' })

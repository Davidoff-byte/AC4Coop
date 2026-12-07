# S-release: the shipped build boots, links and stays up. Pre-registered 2026-12-01, before its first run. S-link with the
# v2 RELEASE ASI (no DevTools pilot: the boot relies on [Boot] AutoContinue) and the shipped ini as it is, from the Havana
# boot save, 6 min idle. PASS iff S-link PASSes (B1-B5: build named, hooks, in world, tick rate, alive and no crash;
# L1-L6: roles, joins, no recovered drops, clock, beats, stream), with the L6 reload exception, and 0 crash contexts.
#   Run 1 (fbe094f build 28A080A8): FAIL (B3, B4: in world never; L5): AutoContinue pressed start, then both copies stayed
#   at the single-player / multiplayer tiles, which have no code callback (TitleMenuRoot sub_19F4500); the DevTools runs
#   got past them only through the pilot's A pulses. No crash; the link held.
#   Fixed before run 2 (checks unchanged): with AutoContinue and no pilot, a boot pad answers XInputGetState pad 0 with A
#   pulses between press start and the save choice (at most 120 s).
#   Run 2 (494735a build 19E0EDAB): FAIL (B3, B4): the boot pad never started: it stood down for [Pilot] Enabled=1, which
#   S-boot writes into every test ini, though a Release build has no pilot. Fixed before run 3: only DevTools builds read it.
#   Run 3 (da8c8b5 build E4803803): FAIL (B3, B4): the pad was on, press start fired, the tile was never confirmed. The pilot
#   also answers XInputGetCapabilities (pad 0 a connected gamepad); the boot pad now does too, and logs its polls (run 4).
#   Run 4 (c7c4d68 build CB87D3D0): FAIL (B3, B4): the pad answered 0 polls: the game polls XInput only while it believes it
#   has the focus, and the rig's windows are in the background (the pilot fakes the focus too). The pad now answers
#   GetForegroundWindow / GetActiveWindow with the game's window inside its boot window (run 5).
#   Run 5 (b1ff2e1 build 4563D3F4): FAIL (B3, B4): 0 polls again: the focus answer waited for a clock that only GetState
#   started (never called without the focus). Fixed for run 6: the clock starts at the first answer after press start.
#   Run 6 (f8ebc96 build C6FFD894): FAIL (B3, B4): 0 polls again: the pilot reports pad 0 connected from the start; a pad
#   that appears after press start is not polled. Fixed for run 7: connected (idle) from the patch until the save choice.
#   Run 7 (f3279ae build 413AD613): PASS (B1-B5 and L1-L6 on both, 0 crash contexts): the pad answered 3025 / 3012 polls
#   and chose the save at 64.9 / 61.3 s, unattended.
#   Run 8 (c5bda23 build 81D743E9, the new sea / world defaults, 2026-12-05 05:47-05:53): PASS (B1-B5 and L1-L6 on both,
#   32 hook sites, 0 crash contexts). Watch: the host's median tick 27.4 Hz (guest 56.1; run 7: 60.1 both).
#   From 2026-12-07 the shipped ini has [Boot] AutoContinue=0 (the owner chooses the save); S-boot sets Boot.AutoContinue=1 in
#   every test ini, so this scenario still boots unattended (the shipped ini plus that one override).
#   tools\scenarios\S-release.ps1 -Asi bin\v2\Release\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 6,
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom
$link | Select-Object -Last 12
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-release FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[Build\]' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
"S-release L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
"S-release " + $(if ($r.L -and $r.C) { 'PASS' } else { 'FAIL' })

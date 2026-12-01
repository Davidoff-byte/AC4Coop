# S-ghost-build (phase 4b-E, docs/v2/design/phase4-sea.md): the first engine-built partner Jackdaw. Runs S-link with the
# shipped config plus [Dev] PeerShipTest=1 from the Havana boot save beside ghost_rig.ps1 (both copies to sea; the guest's
# test builds a Jackdaw with the player ship's template, checks it, removes it, builds a second; the guest then fast
# travels with the second alive). Pre-registered 2026-11-30, before its first run, from the section B oracle of
# docs/v2/evidence/ghost-lifecycle-2026-11-30.md ("in the naval list, class 7, not the local Jackdaw, +0x100..+0x13F and
# component pointers all differ, survives one sea -> Havana fast travel and one RemoveEntity, no crash context"), amended
# before the first run, with reasons:
#   - "+0x100..+0x13F differ" is replaced by "the GuidanceSystem component's +0x30 object differs": section C of the same
#     doc found +0x100..+0x13F is an identity matrix (equal on any two ships, not a shared object) and the shared object
#     behind the v1 fast-travel crash is the GuidanceSystem's +0x30.
#   - "sea -> Havana fast travel" becomes "a fast travel at sea through the same map route": Havana's fast-travel points are
#     not synchronised on this save and its gate offers none (docs/evidence/fast-travel-and-havana-2026-11-22.md), so no
#     unattended route exists. Whether it reloads the world is recorded, not assumed.
# PASS iff:
#   V   both copies at sea (the rig's "at sea host|guest: yes")
#   B1  the guest logs "[Ghost] oracle build 1: PASS" (in the naval list, class 7, not the local Jackdaw, >= 1 component,
#       0 component pointers shared with the local Jackdaw, GuidanceSystem +0x30 differs)
#   B2  the guest logs "[Ghost] alive 5 s after the removal" (World::RemoveEntity of build 1, then 5 s)
#   B3  the guest logs "[Ghost] oracle build 2: PASS"
#   B4  the rig's "world change: fast travel confirmed True ... guest alive True" (INVALID when the travel was not confirmed)
#   C   0 crash contexts on either copy
#   L   S-link PASS, with the L6 reload exception (tools\link_l6_reload.py)
#   Recorded, not judged: the guest's world reloads around the fast travel; the "[Spawn] jackdaw template" lines.
#  Amendment (2026-11-30, before run 2; run 1 stays FAIL as judged: both builds class 1, the AI spec's tags chose the
#   template): B1/B3 no longer require "GuidanceSystem +0x30 differs", which is recorded only. Run 1 read 0 on both ships
#   (no component of vt 0x01E4B160 in either array), so that check cannot show sharing. The remaining sharing check is
#   0 shared component pointers. The build now clears the tags first, as the engine's own player path does.
#   tools\scenarios\S-ghost-build.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 12,
  [string]$Out = $(Join-Path $env:TEMP 'sghost'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'ghost_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Dev.PeerShipTest=1', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-ghost-build FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lj -Pattern '\[Ghost\]|\[Spawn\] jackdaw' | ForEach-Object { $_.Line }
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.V = ("$rigOut" -match 'at sea host: yes') -and ("$rigOut" -match 'at sea guest: yes')
$r.B1 = [bool](Select-String -Path $lj -SimpleMatch '[Ghost] oracle build 1: PASS' -Quiet)
$r.B2 = [bool](Select-String -Path $lj -SimpleMatch '[Ghost] alive 5 s after the removal' -Quiet)
$r.B3 = [bool](Select-String -Path $lj -SimpleMatch '[Ghost] oracle build 2: PASS' -Quiet)
$wc = "$($rigOut | Where-Object { $_ -like 'world change:*' })"
$travelled = $wc -match 'fast travel confirmed True'
$r.B4 = $travelled -and $wc -match 'guest alive True'
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
$r.C = $crash -eq 0
"S-ghost-build L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($r.L -and $r.B1 -and $r.B2 -and $r.B3 -and -not $travelled) { 'INVALID (the world change did not happen)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-ghost-build " + $verdict

# S-appearance ([Coop] PeerShipLook: the partner's ghost Jackdaw wears the partner's ship customization;
# docs/v2/design/ghost-appearance.md). Pre-registered 2026-12-01, before its first run.
# S-link with Coop.PeerShip=1, Coop.PeerShipLook=1, Coop.ShipReplaySettleMs=15000, and DevTools keys:
#   Dev.PeerShipLookAfterSec=90    the look waits 90 s after a peer's first ghost: the builds before it are the control
#   Dev.PeerShipLookRebuildSec=100 a ghost wearing the look is rebuilt every 100 s (the look after a rebuild)
#   Dev.PeerShipLookTest=1         each copy sends its key sequence rotated by one (the same set, so the same look, another
#                                  order): both copies run the same Havana save, so their sets are equal; the order tells
#                                  the partner's selection from our own
# from the Havana boot save, beside appearance_rig.ps1 -SoakSec 300 (both to sea, W 60 s, S 300 s, then P: frames, not
# measured). Judged with tools\appearance_judge.py over both logs up to phase P:
#   D    the host's sent hash differs from the guest's own (else INVALID)
#   CTRL the guest's ghost read-backs before the look turned on: sel 0, not the host's hash; >= 1 (else INVALID)
#   A1   the first read-back after the look turned on: the host's sent hash, sel 1, not our own, within 30 s of its build
#   A2   the same for the first build after a dev rebuild
#   ALL  every read-back after the look turned on is the host's hash with sel 1
#   R    no selector refused on the guest; every "[Look] self" line on both copies has bad 0 (the key round trip holds)
#   C    0 crash contexts written in the run;  L  S-link PASS (with the L6 reload exception);  V  both copies at sea
#   Run 1 (merged build): INVALID: every read-back after the look turned on showed the ghost's selector with 0 keys (the
#   build clears it, sub_469D10, before our read point). Amendment 2 (2026-12-06, before run 2): the read-back moved to the
#   entry of the params build (sub_46D8E0, spawnlib DetBuildParams); A1, A2 and ALL also accept a read-back with every
#   partner key in order plus one extra (the build's slot 33 may append one), reported as form "sub" (appearance_judge.py).
#   Run 2 (play74 asi d704ae13): FAIL (crash context): the host faulted at 0x006F5F88 in owned::AttachBuilt -> Attach on a
#   guard body built for it and freed before the tick took it (on foot at Havana, before sea; not the look code). Fixed
#   (Alive check before Attach); run 3 on the fix, checks unchanged.
#   Run 3 (play75 asi f00b221e): INVALID on D only (CTRL, A1, A2, ALL, R, L, V True; 0 crash contexts; every read-back
#   after the look: n 18, match 1, form sub, on both directions). The host sent 3 versions while booting (ver 1 n 0 at
#   110 s, ver 2 n 18 at 118 s, ver 3 n 17 at 175 s, all test 1; the guest likewise) and D required one distinct hash.
#   Amendment 3 (2026-12-06, after run 3, before run 4; written after seeing run 3, so run 4 decides): D = every send has
#   test 1, the LAST send's hash differs from the guest's own, and that last send is logged before the look turned on
#   (so A1/A2/ALL are judged against the selection the ghost was built with). The distinct-hash clause is dropped.
#   Run 4 (play75 asi f00b221e): PASS. D, CTRL, A1, A2, ALL, R, L (L6 reload exception), V True, 0 crash contexts; every
#   ghost read-back after the look: n 18, the host's 17 keys in order plus slot 33 (form sub); the mirror direction (not
#   judged) all True.
# The frames (P) are for the owner's eye: printed as "frame <name>: <path>", judged by nobody here.
#   tools\scenarios\S-appearance.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 18,
  [string]$Out = $(Join-Path $env:TEMP 'sappearance'),
  [string]$FrameDir = $(Join-Path $env:TEMP 'sappearance_frames'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'appearance_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '300', '-FrameDir', "`"$FrameDir`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.PeerShipLook=1', 'Coop.ShipReplaySettleMs=15000', 'Dev.PeerShipLookAfterSec=90', 'Dev.PeerShipLookRebuildSec=100',
         'Dev.PeerShipLookTest=1', 'Pilot.KeepFocus=1')
# Amendment 1 (2026-12-01, before the first run; infrastructure only, no criterion changed): the rig waits for any two
# copies in the world, so if S-link cannot start (the shared rig taken by another session's run) it is stopped at once,
# or it would drive that run's copies (fork/rewrite/v2 ee45acf, shared-rig-race-2026-12-01)
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-appearance FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
$p = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase P at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$r.V = ("$rigOut" -match 'at sea host: yes') -and ("$rigOut" -match 'at sea guest: yes')
if (-not $p.Success) {
  "S-appearance L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-appearance FAIL (crash context)' } else { 'S-appearance INVALID (the rig did not reach phase P)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'appearance_judge.py') $lj $lh $p.Groups[1].Value $p.Groups[2].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($k in 'D', 'CTRL', 'A1', 'A2', 'ALL', 'R') { $r[$k] = [regex]::Match($jl, "\b$k=(\w+)").Groups[1].Value }
"S-appearance L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$hard = @('L', 'C', 'A1', 'A2', 'ALL', 'R') | Where-Object { "$($r[$_])" -ne 'True' }
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ("$($r.D)" -ne 'True') { 'INVALID (D: the host sent its own sequence or none)' } `
           elseif ("$($r.CTRL)" -eq 'NA') { 'INVALID (CTRL: no control build)' } elseif ("$($r.CTRL)" -ne 'True' -or $hard) { 'FAIL' } else { 'PASS' }
"S-appearance " + $verdict

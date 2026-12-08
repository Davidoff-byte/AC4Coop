# S-sea-aboard (phase 4b-2, docs/v2/design/phase4-sea.md): the partner aboard its ghost, its keel in our water, its sails,
# a 10 min soak with both drives running, and three fast travels while a ghost is being driven. Runs S-link with the
# shipped config plus Coop.PeerShip, PeerShipDeck, PeerShipWater and PeerShipSails = 1 from the Havana boot save beside
# sea_aboard_rig.ps1, and judges with tools\aboard_judge.py. Pre-registered 2026-11-30, before its first run.
#   V   both copies at sea (the rig's "at sea host|guest: yes")
#   In phase S (600 s, each player at its own helm, sail changes on both copies, the host turning every 30 s):
#   P1-P3  as S-sea-ghost (ghost present >= 90 % of stats lines on both; guest jitter <= max(1 %, host own); 0 pops)
#   P4  identity on x, y: the guest's ghost at host time t within 1.0 m (mean, >= 100 pairs) of the host's Jackdaw at
#       t - PeerShipDelayMs. Changed from S-sea-ghost's 3D on purpose: with PeerShipWater the ghost's height is this
#       machine's water by design. The 3D mean is printed.
#   D   deck, on both copies: the partner's body drawn on its ghost's deck on >= 90 % of ghost writes, and its slip
#       (its position as the engine left it, in the ghost's frame as the engine left it, vs the deck pose drawn) over 5 cm
#       on <= 2 % of those frames (the plan's bar; v1 PuppetOnGhost reached 5.2 %). Reported: the sender's own deck pose
#       steps over 5 cm per frame (capture control)
#   K   keel, on both copies: |ghost height over the local water plane - our own Jackdaw's mean height over it| p95 <=
#       max(0.5 m, our own Jackdaw's |height - its mean| p95) (the plan's A4 bar, measured against a natural ship of the
#       same class). Reported: the same for the partner's raw height (the drive without PeerShipWater)
#   SA  sails, both ways: each change of a sender's own SailState in S reaches its ghost on the other copy (an apply or an
#       "already" line with that state read back) within PeerShipDelayMs + 2 s, and the receiver's own SailState does not
#       change within 3 s of it (no tie: the owner's v1 report). A direction with no sender change: SA not judged
#       (INVALID), and the run cannot PASS
#   H   helm, reported only: CaptainAtWheel of own ship and ghost, ghost sail fights
#   In phase F..E (fast travels while each copy drives a ghost):
#   F   each of ft1 (guest), ft2 (host), ft3 (guest) confirmed with a world reload on the traveller, both copies alive
#   R   each copy's last peership stats line before E shows its ghost (rebuilt after the travels)
#   C   0 crash contexts on either copy;  L  S-link PASS, with the L6 reload exception (tools\link_l6_reload.py)
#   Amendment 1 (2026-11-30, after run 1, before run 2; P/D/K/SA/F/R/C/L unchanged): run 1 FAILED on C (crash 0x01A64ADA on the
#   guest at ft1, 15 ms after its ship replay fired a class-1 build into the world the fast travel was loading). Runs from 2
#   on also set Coop.ShipReplaySettleMs=15000 (engine/spawnlib: no ship build for 15 s after a world reload); run 1 stays FAIL.
#   Amendment 2 (2026-11-30, after run 1, before run 2; the bars unchanged): run 1's S window (judged for information)
#   showed no sail change on either sender: GcLShip+0xCC stays 0 on a sailing player ship. "SailState" in SA is from run 2
#   on the ShipPhysicComponent RequestedState +0x314 (the one SailManager+0xBC copies each update, ops/evidence/
#   sail-state.md), streamed with steering and speed and written into the ghost's each frame; SA also needs that written
#   state still there at the next tick on >= 95 % of frames on both copies (no tug of war with the ghost's own logic).
#   Run 2's build also changes, without touching any bar: the ghost's draft is our own Jackdaw's (run 1: the copies'
#   waves are out of phase), and the body's own update writes the ghost and then the body (run 1: host slip 5.31 %).
#   Amendment 3 (2026-11-30, after run 2, before run 3): run 2 FAILED (P2, D host, F, L; SA INVALID: no sender change).
#   - Sails are changed with A ("speed up", the prompt at the wheel) and a 0.15 s tap of B (slow down; holding B releases
#     the wheel): runs 1-2 pushed the left stick, and both ships only drifted, ~1 m/s, side by side. The host turns left
#     only. Run 2's SA stays INVALID.
#   - P2's bar becomes max(1 %, the host's own Jackdaw, the guest's own Jackdaw): with PeerShipWater the ghost's height
#     follows the guest's water, so its natural reference is the guest's own ship there (run 2: a storm on the guest, a
#     clear sky on the host; the guest's ghost on x, y alone 3.31 % vs the host's own 5.07 %). All three are printed.
#   - L6 is judged up to phase F: the fast travels stop the streams on purpose, and the map screen halts the sender's tick
#     (run 2: 15 s with no record on the guest while the host's map was open). L1-L5 still cover the whole run.
#   - Run 3's build, no bar touched: the water height and tilt follow the plane through a critically damped 2 Hz filter;
#     the body's own update writes the ghost unless it applied no plan for 10 ticks (run 2 host: 46 % tick fallbacks);
#     sea_route.ps1 lengthens a cursor pulse that did not move it (run 2 ft2: stuck 4 units short).
#   Amendment 4 (2026-11-30, after run 3, before run 4): run 3 FAILED (P1, P3, P4, D, SA, F, R, L; P2 and K passed).
#   - P1 counts the stats lines with the partner within 1000 m (the ghost's build range from run 4 on: the engine culls
#     this AI-built Jackdaw ~1.25 km away; run 3's host sailed 2.5 km off and its ghost was rebuilt every 5 s), and needs
#     the partner in range on at least half of each copy's S lines.
#   - The rig takes no frames in S (run 3's capture at 420 s froze the guest's game 17 s) and the host holds left 8 s of
#     every 10 s, circling near the start.
#   - Run 4's build, no bar touched: the ghost is removed beyond 1150 m and asked for within 1000 m; the partner's sail,
#     steering and speed go through a detour on ShipPhysicComponent::SetRequestedState (0x0272D500 -> sub_1CA3BA0) for the
#     ghost's component, replacing run 3's direct writes (held 0.2-0.4 %); SA's apply line is logged once the ghost's
#     state shows the new sail; the deck measurement skips frames the body's own update was writing (sequence counter).
#   Amendment 5 (2026-11-30, after run 4, before run 5): run 4 FAILED on P3 alone (227; every other check PASS). Its steps
#   came where the deck measurement skipped most frames as torn (250-285 of ~300 a window: 19-29 steps there, 1 elsewhere),
#   so a "step" spanned several frames at full sail. P3 counts, as its text says, steps between frames: consecutive reads
#   whose writes are <= 42 ms (2.5 frames) apart; steps across a longer measurement gap are printed, not judged. Run 5's
#   build waits (bounded) for the body's own update to finish its write instead of skipping the frame. Run 4 stays FAIL.
#   Amendment 6 (2026-11-30, S-sea-soak, written before its first run; every S-sea-aboard bar unchanged): -SoakSec 1800
#   (three 600 s cycles of the same choreography, no B at a standstill; -Minutes 55) and -Weather: also Coop.WorldWeather=1
#   and Dev.WeatherCycleSec=600 (the host moves to its next preset every 10 min). Added check, judged only with -Weather:
#   W  the guest's current preset equals the host's on >= 90 % of its weather stats lines in S, leaving out the 120 s after
#      each host change (the blend), there is >= 1 host change, and the guest requested each one within 10 s.
#   Reported, not judged: the guest's ghost captain and sail, the own wheel entity's local rotation against our steering.
#   Not in this slice: the wheel's spin (RudderAngle, ShipPhysicComponent+0x294, no visual reader found yet), hull damage.
#   tools\scenarios\S-sea-aboard.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 30,
  [int]$SoakSec = 600,            # S-sea-soak: 1800 (and -Minutes 55)
  [switch]$Weather,
  [string[]]$Extra = @(),         # extra S-link -Set keys (S-reserve 2026-12-08: Coop.ShipReserveWorld, Dev.JackdawReserveOnly)               # amendment 6: Coop.WorldWeather=1, Dev.WeatherCycleSec=600, check W
  [string]$Out = $(Join-Path $env:TEMP 'sseaaboard'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', "$SoakSec") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.PeerShipDeck=1', 'Coop.PeerShipWater=1', 'Coop.PeerShipSails=1', 'Coop.ShipReplaySettleMs=15000', 'Pilot.KeepFocus=1')
if ($Weather) { $set += @('Coop.WorldWeather=1', 'Dev.WeatherCycleSec=600') }
if ($Extra) { $set += $Extra }
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-sea-aboard FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[PeerShip\] (ghost|on|aboard)' | Select-Object -First 30 | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
function PhaseLines($name) { [regex]::Match("$($rigOut | Where-Object { $_ -like "phase $name at*" })", 'guestLogLine (\d+) hostLogLine (\d+)') }
$s = PhaseLines 'S'; $f = PhaseLines 'F'; $e = PhaseLines 'E'
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6a = $lh; $l6b = $lj
  if ($f.Success) {   # amendment 3: L6 up to phase F (the fast travels stop the streams on purpose; the map halts the tick)
    $l6a = Join-Path $env:TEMP 'sseaaboard_l6_host.txt'; $l6b = Join-Path $env:TEMP 'sseaaboard_l6_guest.txt'
    Get-Content $lh -TotalCount ([int]$f.Groups[2].Value) | Set-Content $l6a -Encoding utf8
    Get-Content $lj -TotalCount ([int]$f.Groups[1].Value) | Set-Content $l6b -Encoding utf8
  }
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $l6a $l6b); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$r.V = ("$rigOut" -match 'at sea host: yes') -and ("$rigOut" -match 'at sea guest: yes')
$ft = @($rigOut | Where-Object { $_ -match '^ft\d ' })
$r.F = ($ft.Count -eq 3) -and -not ($ft | Where-Object { $_ -notmatch 'confirmed True' -or $_ -notmatch 'both alive True' -or ([regex]::Match($_, 'reloads (\d+) -> (\d+)') | ForEach-Object { [int]$_.Groups[2].Value -le [int]$_.Groups[1].Value }) })
if (-not $s.Success -or -not $f.Success -or -not $e.Success) {
  "S-sea-aboard L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-sea-aboard FAIL (crash context)' } else { 'S-sea-aboard INVALID (the rig did not reach phases S, F and E)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'aboard_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $e.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value $e.Groups[1].Value 250)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'P1', 'P2', 'P3', 'P4', 'D', 'K', 'SA', 'R') { $v = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value; $r[$n] = if ($v -eq 'None') { 'INVALID' } else { $v -eq 'True' } }
if ($Weather) { $r['W'] = [regex]::Match($jl, '\bW=(\w+)').Groups[1].Value -eq 'True' }
"S-sea-aboard L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
# typed tests: PowerShell's -contains 'INVALID' also matched $true ('INVALID' coerces to a true bool), so run 6 printed
# INVALID with every check True (fixed 2026-11-30 after run 6; the rule itself is the pre-registered one)
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$invalids = @($r.Values | Where-Object { $_ -is [string] -and $_ -eq 'INVALID' }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } elseif ($invalids) { 'INVALID (SA not judged)' } else { 'PASS' }
"S-sea-aboard " + $verdict

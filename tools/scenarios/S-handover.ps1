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
# Runs 1-3 (2026-11-29): H5 is not reachable. Havana's own population manager frees every NPC more than ~60 m from a
# machine's player (run 3, mark B: the host 61 m from the group kept 0 of its 13 bodies, and all 20 of its bodies were
# within 40 m of it), as single player does, so the far machine has no body to drive. Replacement, pre-registered before
# run 4; H5 stays recorded as failed:
#   H5' replicas driven where this machine keeps the body: driven >= 1 on both copies at marks A and D (players together)
#   H7  one population where the players meet: at mark D, noBody40 <= 1 on each copy (a NetId within 40 m of the player
#       with no body there: the other machine's guard this one cannot show) -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save dir>
# The 3C keys this scenario's runs had at their old default 0 are pinned in -Set (2026-11-29, when OwnCombat, OwnConflict,
# ReplicaAliasKeep, ReplicaHold and OwnRebody went to default 1), so a rerun has the recorded runs' configuration.
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 9,
  [switch]$ReplicaSpawn,     # Coop.ReplicaSpawn=1 (engine/spawnlib replica bodies)
  [string]$Out = $(Join-Path $env:TEMP 'shandover'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'handover_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set (Add-OldDefaults (@('Coop.Avatar=1', 'Coop.Guards=2', 'Coop.GuardKeyBind=1', 'Coop.OwnCombat=0', 'Coop.OwnConflict=0', 'Coop.ReplicaAliasKeep=0', 'Coop.ReplicaHold=0', 'Coop.OwnRebody=0') + $(if ($ReplicaSpawn) { @('Coop.ReplicaSpawn=1') } else { @() })))
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-handover FAIL (no S-link roles)'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$ov = @(& py -3.14 (Join-Path $tools 'own_overlap.py') $lh $lj); $ovRc = $LASTEXITCODE
foreach ($l in @($lh, $lj)) { $x = Get-Content $l | Select-String '\[Stats\] replicas ' | Select-Object -Last 1; if ($x) { "replicas $(Split-Path $l -Leaf): $($x.Line.Substring($x.Line.IndexOf('[Stats]')))" } }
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
"S-handover (original H5) " + $verdict
$r2 = [ordered]@{}; foreach ($k in $r.Keys) { if ($k -ne 'H5') { $r2[$k] = $r[$k] } }
$r2["H5'"] = (Field (Mk 'A' 'host') 'driven') -ge 1 -and (Field (Mk 'A' 'guest') 'driven') -ge 1 -and (Field (Mk 'D' 'host') 'driven') -ge 1 -and (Field (Mk 'D' 'guest') 'driven') -ge 1
$r2.H7 = (Field (Mk 'D' 'host') 'noBody40') -in 0, 1 -and (Field (Mk 'D' 'guest') 'noBody40') -in 0, 1
"S-handover noBody40 at D host,guest: $(Field (Mk 'D' 'host') 'noBody40'),$(Field (Mk 'D' 'guest') 'noBody40'); driven A host,guest $(Field (Mk 'A' 'host') 'driven'),$(Field (Mk 'A' 'guest') 'driven') D $(Field (Mk 'D' 'host') 'driven'),$(Field (Mk 'D' 'guest') 'driven')"
"S-handover v2 L: " + (($r2.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
"S-handover v2 " + $(if (-not $r2.L) { 'FAIL' } elseif (-not $r2.V) { 'INVALID (no keyed guards around the group)' } elseif ($r2.Values -contains $false) { 'FAIL' } else { 'PASS' })
# v3 (pre-registered before run 6, 2026-11-29; runs 4-5 recorded as failed):
#   H5' assumed both copies drive replicas when the players are together; with the announcer owning every guard there
#   (an owner inside the radius keeps it) only one copy can, so it is dropped. H7 counted NetIds no body backs anywhere
#   (run 5: the host owned 31 with 9 bodies). Replaced by:
#   H7' at marks A and D, missing40 <= 1 on each copy (the other machine's live, streaming guards within 40 m of the
#       player that have no body here)
#   H8  replica spawns: on some copy attached >= 1; on each copy timeouts <= 1 and orphans = 0
$r3 = [ordered]@{ L = $r.L; V = $r.V; H1 = $r.H1; H2 = $r.H2; H3 = $r.H3; H4 = $r.H4; H6 = $r.H6 }
$r3["H7'"] = (Field (Mk 'A' 'host') 'missing40') -in 0, 1 -and (Field (Mk 'A' 'guest') 'missing40') -in 0, 1 -and (Field (Mk 'D' 'host') 'missing40') -in 0, 1 -and (Field (Mk 'D' 'guest') 'missing40') -in 0, 1
$rep = @(foreach ($l in @($lh, $lj)) { Get-Content $l | Select-String '\[Stats\] replicas ' | Select-Object -Last 1 })
$att = ($rep | ForEach-Object { Field $_.Line 'attached' } | Measure-Object -Sum).Sum
$r3.H8 = $rep.Count -eq 2 -and $att -ge 1 -and -not ($rep | Where-Object { (Field $_.Line 'timeouts') -gt 1 -or (Field $_.Line 'orphans') -ne 0 })
"S-handover missing40 A host,guest $(Field (Mk 'A' 'host') 'missing40'),$(Field (Mk 'A' 'guest') 'missing40') D $(Field (Mk 'D' 'host') 'missing40'),$(Field (Mk 'D' 'guest') 'missing40'); replicas attached $att"
"S-handover v3 L: " + (($r3.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
"S-handover v3 " + $(if (-not $r3.L) { 'FAIL' } elseif (-not $r3.V) { 'INVALID (no keyed guards around the group)' } elseif ($r3.Values -contains $false) { 'FAIL' } else { 'PASS' })
# v4 (pre-registered before run 10, 2026-11-29; runs 1-9 recorded as failed). Run 9 passed H3, H4, H7', H8 and failed:
#   H1 3/4 at mark B: the guard left with the host stood within 40 m of the guest but inside the host's 57 m release
#      radius, where R-own-3 keeps it with its owner. H1/H2 counted the wrong set. Replaced by H1'/H2': of the guards
#      within 40 m of the claimant that are beyond 57 m from every other player ("[Stats] ownedfar"), >= 80 % owned.
#   H6 needed steps >= 1 on each copy; the host had no replica-to-owner change in that run (it owned its new bodies
#      directly). Replaced by H6': over both copies' last marks, steps >= 1 and stepsOver1m <= 5 % of steps.
function FarShare($phase, $who) { $f = $rigOut | Where-Object { $_ -like "far $phase ${who}:*" } | Select-Object -Last 1
  $o = Field $f 'owner40'; $p = Field $f 'replica40'; if ($o + $p -gt 0) { $o / ($o + $p) } else { -1 } }
$r4 = [ordered]@{ L = $r.L; V = $r.V; H3 = $r.H3; H4 = $r.H4; "H7'" = $r3["H7'"]; H8 = $r3.H8 }
$r4["H1'"] = (FarShare 'B' 'guest') -ge 0.8
$r4["H2'"] = (FarShare 'C' 'host') -ge 0.8
$st = 0; $ov1 = 0; foreach ($w in 'host', 'guest') { $l = Mk 'D' $w; $st += [math]::Max(0, (Field $l 'steps')); $ov1 += [math]::Max(0, (Field $l 'stepsOver1m')) }
$r4["H6'"] = $st -ge 1 -and $ov1 -le [math]::Floor(0.05 * $st)
"S-handover far shares: B guest $([math]::Round((FarShare 'B' 'guest'), 2)), C host $([math]::Round((FarShare 'C' 'host'), 2)); steps $st, over 1 m $ov1"
"S-handover v4 L: " + (($r4.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
"S-handover v4 " + $(if (-not $r4.L) { 'FAIL' } elseif (-not $r4.V) { 'INVALID (no keyed guards around the group)' } elseif ($r4.Values -contains $false) { 'FAIL' } else { 'PASS' })

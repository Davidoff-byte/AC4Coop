# S-shipped: the shipped template as it is (no -Set beyond S-boot's [Pilot] Enabled=1), two copies idle at a boot save
# for -Minutes. A smoke soak of the default config, not a feature test. Pre-registered 2026-11-29, before its first run
# (owner: Avatar=2, Guards=2, GuardKeyBind=1, ReplicaSpawn=1 and the five 3C keys on by default). PASS iff:
#   L   S-link PASS (link, clock, boot, alive, no crash), with S-combat-own's reload exception for L6
#       (tools\link_l6_reload.py), since a player the guards kill reloads its checkpoint
#   D1  both copies' "[Config]" lines read Avatar=2 Guards=2 GuardKeyBind=1 ReplicaSpawn=1 OwnCombat=1 OwnConflict=1
#       ReplicaAliasKeep=1 ReplicaHold=1 OwnRebody=1
#   D2  both copies log >= 1 "[Stats] owned" line with entries >= 1 (the ownership module ran with guards in its table)
#   D3  tools\own_overlap.py finds 0 keys owned on both copies at once
#   From 2026-11-30 (OwnNear default 1; pre-registered before that soak): D1 also reads OwnNear=1; everything else unchanged.
#   From 2026-11-30 later (ReplicaBlind default 1, before that soak): D1 also reads ReplicaBlind=1.
#   From 2026-11-30 evening (BuildLock default 1, before that soak; S-sea-ai -GuestFirst G1 PASS in runs 26 and 28 after
#   10 crashes in 10 contexts without it): D1 also reads BuildLock=1, and D4: each copy logs >= 1 "[Avatar] puppet of
#   peer ... spawned" line and a "[Stats] buildlock" line with ours >= 1 (the puppet was built under the lock).
#   From 2026-11-30 night (AiShips and ShipReplay default 1, before that soak; S-sea-ai PASS runs 18 and 28, G1 PASS runs 26
#   and 28): D1 also reads AiShips=1 ShipReplay=1, and D5: each copy logs "[Ship] on (... ShipReplay 1)" and >= 1
#   "[Stats] ships" line (host or guest form), and the guest's last "[Stats] shipreplay" line has submitFail=0 and
#   cloneFail=0 (no replay error on foot in Havana). Everything else unchanged.
#   tools\scenarios\S-shipped.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <boot save dir>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [string]$SaveFrom = '',
  [int]$Minutes = 10,
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here
$linkArgs = @{ Asi = $Asi; Ini = $Ini; Minutes = $Minutes; GameDir = $GameDir }
if ($SaveFrom) { $linkArgs.SaveFrom = $SaveFrom }
$link = & (Join-Path $here 'S-link.ps1') @linkArgs
$link | Select-Object -Last 6
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-shipped FAIL (no S-link roles)'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$want = [ordered]@{ Avatar = 2; Guards = 2; GuardKeyBind = 1; ReplicaSpawn = 1; OwnCombat = 1; OwnConflict = 1; ReplicaAliasKeep = 1; ReplicaHold = 1; OwnRebody = 1; OwnNear = 1; ReplicaBlind = 1; BuildLock = 1; AiShips = 1; ShipReplay = 1 }
$d1 = $true; $d2 = $true
foreach ($p in $lh, $lj) {
  $lines = @(Get-Content $p)
  foreach ($k in $want.Keys) {
    $c = $lines | Select-String "\[Config\] . \[Coop\] $k=(-?\d+)" | Select-Object -First 1
    $v = if ($c) { [int]$c.Matches[0].Groups[1].Value } else { $null }
    if ($v -ne $want[$k]) { $d1 = $false; "D1 $(Split-Path $p -Leaf): $k=$v (want $($want[$k]))" }
  }
  $ent = @($lines | Select-String '\[Stats\] owned self=\d+ entries=(\d+)' | ForEach-Object { [int]$_.Matches[0].Groups[1].Value })
  "D2 $(Split-Path $p -Leaf): $($ent.Count) owned stats lines, max entries $(if ($ent) { ($ent | Measure-Object -Maximum).Maximum } else { 0 })"
  if (-not ($ent | Where-Object { $_ -ge 1 })) { $d2 = $false }
}
$ov = @(& py -3.14 (Join-Path $tools 'own_overlap.py') $lh $lj); $ovRc = $LASTEXITCODE
$ov | Select-Object -First 3
$r.D1 = $d1; $r.D2 = $d2; $r.D3 = $ovRc -eq 0
$d4 = $true
foreach ($p in $lh, $lj) {
  $sp = @(Select-String -Path $p -Pattern '\[Avatar\] puppet of peer \d+ spawned').Count
  $bl = Select-String -Path $p -Pattern '\[Stats\] buildlock ours=(\d+)' | Select-Object -Last 1
  $ours = if ($bl) { [int]$bl.Matches[0].Groups[1].Value } else { 0 }
  "D4 $(Split-Path $p -Leaf): puppet spawns $sp, buildlock ours $ours"
  if ($sp -lt 1 -or $ours -lt 1) { $d4 = $false }
}
$r.D4 = $d4
$d5 = $true
foreach ($p in $lh, $lj) {
  $on = @(Select-String -Path $p -Pattern '\[Ship\] on \(.*ShipReplay 1\)').Count
  $st = @(Select-String -Path $p -Pattern '\[Stats\] ships (host|guest) ').Count
  "D5 $(Split-Path $p -Leaf): ship module on $on, ships stats lines $st"
  if ($on -lt 1 -or $st -lt 1) { $d5 = $false }
}
$rp = Select-String -Path $lj -SimpleMatch '[Stats] shipreplay' | Select-Object -Last 1
"D5 guest replay: $(if ($rp) { [regex]::Match($rp.Line, 'cloneFail=\d+').Value + ' ' + [regex]::Match($rp.Line, 'submitFail=\d+').Value } else { 'no shipreplay line' })"
if ($rp -and ($rp.Line -notmatch 'cloneFail=0' -or $rp.Line -notmatch 'submitFail=0')) { $d5 = $false }
$r.D5 = $d5
"S-shipped L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
"S-shipped " + $(if ($r.Values -contains $false) { 'FAIL' } else { 'PASS' })

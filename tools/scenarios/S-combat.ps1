# S-combat (docs/v2/design/phase3-combat.md 3c): guest-started combat. Runs S-link with Coop.Guards=1 and
# Coop.Combat=<Arm>, beside combat_rig.ps1, then judges the host's "[Stats] combat" lines the rig marked after phase S
# (the guest provokes) and phase C (the host provokes). Pre-registered 2026-11-29, before the first run:
#   V  context valid: in phase C the host's own player received >= 1 FightDamageEvent (playerFde at C > at S). Without
#      it nobody here fights anybody (e.g. only friendly crew in range) and the run is INVALID, not FAIL.
#   arm 1 (Combat=1): E1 engages >= 1, missed = 0, engageMsMax <= 5000 (first FDE on the guest's body after a guest hit)
#                     E2 hits >= 3 on the guest's body by the end of phase S
#   arm 0 (Combat=0, negative control): N1 hits = 0 and engages = 0 on the guest's body by the end of phase S
#   L  S-link PASS (link, clock, no crash: S-boot B5)
#   tools\scenarios\S-combat.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -Arm 1 [-Minutes 8]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 8,
  [switch]$ToHavana,        # the rig fast-travels both copies from the Dry Tortuga dock into Havana first
  [string]$SaveFrom = '',   # a folder with *.save to boot from (S-boot copies them in and restores the owner's after)
  [string]$Out = $(Join-Path $env:TEMP 'scombat'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList (@('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'combat_rig.ps1')`"", '-Repo', "`"$repo`"") + $(if ($ToHavana) { @('-ToHavana') } else { @() })) -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$linkArgs = @{ Asi = $Asi; Ini = $Ini; Minutes = $Minutes; GameDir = $GameDir }; if ($SaveFrom) { $linkArgs.SaveFrom = $SaveFrom }
$link = & (Join-Path $here 'S-link.ps1') @linkArgs -Set (Add-OldDefaults @('Coop.Avatar=2', 'Coop.Guards=1', "Coop.Combat=$Arm", 'Coop.PuppetNav=1'))   # Avatar=2: the guest's body (run 1 had none)
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut | Where-Object { $_ -notmatch '^\s{5,}' }   # scan rows are indented 5+; census and results print
function Field($line, $name) { $m = [regex]::Match("$line", "\b$name=(\d+)"); if ($m.Success) { [int]$m.Groups[1].Value } else { -1 } }
$s = $rigOut | Where-Object { $_ -like 'mark S:*' } | Select-Object -Last 1
$c = $rigOut | Where-Object { $_ -like 'mark C:*' } | Select-Object -Last 1
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$r.V = (Field $c 'playerFde') -gt (Field $s 'playerFde') -and (Field $s 'playerFde') -ge 0
if ($Arm -eq 1) {
  $r.E1 = (Field $s 'engages') -ge 1 -and (Field $s 'missed') -eq 0 -and (Field $s 'engageMsMax') -ge 0 -and (Field $s 'engageMsMax') -le 5000
  $r.E2 = (Field $s 'hits') -ge 3
} else {
  $r.N1 = (Field $s 'hits') -eq 0 -and (Field $s 'engages') -eq 0
}
"S-combat arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L) { 'FAIL' } elseif (-not $r.V) { 'INVALID (no hostile context: phase C gave the host player no FightDamageEvent)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-combat arm $Arm " + $verdict

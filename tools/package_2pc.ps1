# Builds the two-machine test kit (docs/v2/evidence/two-machine.md): <Out>\AC4Coop-v2-<commit>-2pc\ (+ .zip).
# The shipped package (package_v2.ps1 -Tag 2pc) without its AC4Coop.ini, plus the host and guest inis, the kit scripts
# (tools\two_machine\) and the guide. Unzipped into the game folder. Build output: never commit it.
#   tools\package_2pc.ps1 -AsiCommit <the commit bin\v2\Release was built from, as its log's [Build] line says> [-Out <dir>]
param([Parameter(Mandatory)][string]$AsiCommit, [string]$Out = (Join-Path $PSScriptRoot "..\..\..\dist"))
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..')
$src = Join-Path $PSScriptRoot 'two_machine'
$res = & (Join-Path $PSScriptRoot 'package_v2.ps1') -Out $Out -Tag 2pc
$pkg = (($res | Where-Object { $_ -like 'package *' }) -replace '^package ', '').Trim()
$commit = (git -C $root rev-parse --short HEAD).Trim()
$template = Join-Path $root 'v2\AC4Coop.ini'
$kit = Join-Path $pkg 'AC4Coop-2pc'
New-Item -ItemType Directory -Force $kit | Out-Null
Remove-Item -LiteralPath (Join-Path $pkg 'AC4Coop.ini')
Remove-Item -LiteralPath (Join-Path $pkg 'README.txt')   # the guide covers the install; one text file for the testers

# The template with Section.Key overrides; every key must exist; no BOM (GetPrivateProfileStringA misses the first section).
function Write-Ini($dst, [string[]]$set, [string]$head) {
  $over = @{}; foreach ($kv in $set) { $k, $v = $kv -split '=', 2; $over[$k.ToLower()] = $v }
  $sec = ''
  $lines = foreach ($l in (Get-Content -LiteralPath $template)) {
    if ($l -match '^\s*\[(.+)\]') { $sec = $Matches[1] }
    $name = if ($l -match '^\s*([^;=\s]+)\s*=') { $Matches[1] } else { '' }
    $key = "$sec.$name".ToLower()
    if ($name -and $over.ContainsKey($key)) { "$name=$($over[$key])"; $over.Remove($key) } else { $l }
  }
  if ($over.Count) { throw "keys not in the template: $($over.Keys -join ', ')" }
  [IO.File]::WriteAllLines($dst, [string[]](@($head) + $lines), (New-Object Text.UTF8Encoding $false))
}
# Session 1 (the gated network test): the shipped ini plus helpers. ActionNullGuard=1 since 2026-12-06 (S-2pc amendment 2:
# dry try 3's host crash 0x00681AED, commit 297a9f5).
# Net.JoinerClock=1 since 2026-12-06 (two-machine run 1: the guest's host time froze; S-clock PASS 2026-12-07). Net.VpnCode=1
# since 2026-12-07 (the owner: the game copied the LAN code while only Radmin could connect).
$helpers = @('Coop.PartnerMarker=1', 'Coop.RegroupKey=117', 'Coop.ActionNullGuard=1', 'Net.JoinerClock=1', 'Net.VpnCode=1', 'Coop.SightOwnerRecheck=1', 'Coop.PlayerStatus=1', 'Coop.MissionObserve=1', 'Coop.SaveFollow=1', 'Coop.PuppetPauseIdle=1')
# Session 2 (the feature test, reported only): every player-facing feature on, as the owner's all-on test ini of 2026-12-06.
$all = @('Net.JoinerClock=1', 'Net.VpnCode=1', 'Coop.PuppetGear=2', 'Coop.PuppetOverlay=1', 'Coop.FighterType=1', 'Coop.FighterTypeFallback=1', 'Coop.PuppetBlendLerp=1', 'Coop.AssassinPair=1', 'Coop.AssassinPairExact=1', 'Coop.PlayerStatus=1', 'Coop.MissionObserve=1', 'Coop.SaveFollow=1', 'Coop.HitFx=1', 'Coop.PuppetPauseIdle=1',
         'Coop.PeerShipDeck=1', 'Coop.PeerShipWater=1', 'Coop.PeerShipSails=1', 'Coop.SharedNotoriety=1', 'Coop.ActionNullGuard=1', 'Coop.SightOwnerRecheck=1', 'Coop.SmokeSync=1',
         'Coop.ReplicaDie=2', 'Coop.HiredSync=1', 'Coop.PartnerMarker=1', 'Coop.PeerShipFire=1', 'Coop.RegroupKey=117', 'Coop.TravelFollow=2',
         'Coop.TravelKey=120', 'Coop.WalkPartnerShip=1', 'Coop.SharedRewards=1', 'Coop.PvpShips=1')
Write-Ini (Join-Path $kit 'AC4Coop-HOST.ini') (@('Net.Mode=host') + $helpers) "; AC4Coop two-machine test ($commit): HOST, test 1. The shipped ini plus [Net] Mode=host, PartnerMarker=1, RegroupKey=117, ActionNullGuard=1, [Net] JoinerClock=1."
# JoinCode=F8: not a code, so the guest stays idle until F8 joins the code on the clipboard (an empty JoinCode would
# send to PeerIP 127.0.0.1: S-2pc-local try 2, the guest joined the same-PC host by itself and F8 was refused).
Write-Ini (Join-Path $kit 'AC4Coop-GUEST.ini') (@('Net.Mode=join', 'Net.JoinCode=F8') + $helpers) "; AC4Coop two-machine test ($commit): GUEST, test 1. The shipped ini plus [Net] Mode=join and JoinCode=F8 (not a code: the guest waits for F8, which joins the code on the clipboard; or write the host's code there), PartnerMarker=1, RegroupKey=117, ActionNullGuard=1, [Net] JoinerClock=1."

Write-Ini (Join-Path $kit 'AC4Coop-HOST-ALL.ini') (@('Net.Mode=host') + $all) "; AC4Coop two-machine test ($commit): HOST, test 2. The shipped ini plus [Net] Mode=host and every player-facing feature on."
Write-Ini (Join-Path $kit 'AC4Coop-GUEST-ALL.ini') (@('Net.Mode=join', 'Net.JoinCode=F8') + $all) "; AC4Coop two-machine test ($commit): GUEST, test 2. The shipped ini plus [Net] Mode=join, JoinCode=F8 and every player-facing feature on."

foreach ($f in 'setup.ps1', 'preflight.ps1', 'collect.ps1', 'status.ps1') { Copy-Item -LiteralPath (Join-Path $src $f) -Destination (Join-Path $kit $f) }
$asiHash = (Get-FileHash -LiteralPath (Join-Path $pkg 'AC4Coop.asi') -Algorithm SHA256).Hash.ToLower()
[IO.File]::WriteAllLines((Join-Path $kit 'kit.txt'), [string[]]@("commit=$commit", "asi=$asiHash", "asi_commit=$AsiCommit", "built=$(Get-Date -Format s)"))
$bat = @{
  'Test1-Host.bat'  = 'setup.ps1" -Role host -Session 1'
  'Test1-Guest.bat' = 'setup.ps1" -Role guest -Session 1'
  'Test2-Host.bat'  = 'setup.ps1" -Role host -Session 2'
  'Test2-Guest.bat' = 'setup.ps1" -Role guest -Session 2'
  'Check-Connection.bat'  = 'status.ps1"'
  'Collect-Logs.bat' = 'collect.ps1"'
}
foreach ($k in $bat.Keys) {
  [IO.File]::WriteAllLines((Join-Path $pkg $k), [string[]]@('@echo off', "powershell -NoProfile -ExecutionPolicy Bypass -File `"%~dp0AC4Coop-2pc\$($bat[$k])", 'pause'), (New-Object Text.ASCIIEncoding))
}
$guide = (Get-Content -LiteralPath (Join-Path $src 'HOW-TO-TEST.txt') -Raw).Replace('{COMMIT}', "mod $AsiCommit, kit $commit")
[IO.File]::WriteAllText((Join-Path $pkg 'HOW-TO-TEST.txt'), $guide.Replace("`r`n", "`n").Replace("`n", "`r`n"), (New-Object Text.ASCIIEncoding))
# a plain name for the testers: AC4Coop-CoopTest-<commit> (the commit and the ASI hash are in AC4Coop-2pc\kit.txt)
$final = Join-Path (Split-Path $pkg) "AC4Coop-CoopTest-$commit"
if (Test-Path -LiteralPath $final) { Remove-Item -LiteralPath $final -Recurse -Force }
Move-Item -LiteralPath $pkg -Destination $final
if (Test-Path -LiteralPath "$pkg.zip") { Remove-Item -LiteralPath "$pkg.zip" -Force }
$pkg = $final
$zip = "$pkg.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $pkg '*') -DestinationPath $zip
"kit $pkg"
"zip $zip ($([math]::Round((Get-Item $zip).Length / 1KB)) KB)"
"asi sha256 $asiHash"

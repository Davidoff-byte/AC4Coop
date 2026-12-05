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
$helpers = @('Coop.PartnerMarker=1', 'Coop.RegroupKey=117')
Write-Ini (Join-Path $kit 'AC4Coop-HOST.ini') (@('Net.Mode=host') + $helpers) "; AC4Coop two-machine test ($commit): HOST. The shipped ini plus [Net] Mode=host, PartnerMarker=1, RegroupKey=117."
# JoinCode=F8: not a code, so the guest stays idle until F8 joins the code on the clipboard (an empty JoinCode would
# send to PeerIP 127.0.0.1: S-2pc-local try 2, the guest joined the same-PC host by itself and F8 was refused).
Write-Ini (Join-Path $kit 'AC4Coop-GUEST.ini') (@('Net.Mode=join', 'Net.JoinCode=F8') + $helpers) "; AC4Coop two-machine test ($commit): GUEST. The shipped ini plus [Net] Mode=join and JoinCode=F8 (not a code: the guest waits for F8, which joins the code on the clipboard; or write the host's code there), PartnerMarker=1, RegroupKey=117."

foreach ($f in 'setup.ps1', 'preflight.ps1', 'collect.ps1', 'status.ps1') { Copy-Item -LiteralPath (Join-Path $src $f) -Destination (Join-Path $kit $f) }
$asiHash = (Get-FileHash -LiteralPath (Join-Path $pkg 'AC4Coop.asi') -Algorithm SHA256).Hash.ToLower()
[IO.File]::WriteAllLines((Join-Path $kit 'kit.txt'), [string[]]@("commit=$commit", "asi=$asiHash", "asi_commit=$AsiCommit", "built=$(Get-Date -Format s)"))
$bat = @{
  '2PC-HOST.bat'    = 'setup.ps1" -Role host'
  '2PC-GUEST.bat'   = 'setup.ps1" -Role guest'
  '2PC-STATUS.bat'  = 'status.ps1"'
  '2PC-COLLECT.bat' = 'collect.ps1"'
}
foreach ($k in $bat.Keys) {
  [IO.File]::WriteAllLines((Join-Path $pkg $k), [string[]]@('@echo off', "powershell -NoProfile -ExecutionPolicy Bypass -File `"%~dp0AC4Coop-2pc\$($bat[$k])", 'pause'), (New-Object Text.ASCIIEncoding))
}
$guide = (Get-Content -LiteralPath (Join-Path $src 'TWO-MACHINE-TEST.txt') -Raw).Replace('{COMMIT}', "mod $AsiCommit, kit $commit")
[IO.File]::WriteAllText((Join-Path $pkg 'TWO-MACHINE-TEST.txt'), $guide.Replace("`r`n", "`n").Replace("`n", "`r`n"), (New-Object Text.ASCIIEncoding))
$zip = "$pkg.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $pkg '*') -DestinationPath $zip
"kit $pkg"
"zip $zip ($([math]::Round((Get-Item $zip).Length / 1KB)) KB)"
"asi sha256 $asiHash"

# AC4Coop two-machine kit: make AC4Coop.ini the host's or the guest's (the old one is kept), then run the preflight.
param([Parameter(Mandatory)][ValidateSet('host', 'guest')][string]$Role)
$ErrorActionPreference = 'Stop'
$kit = $PSScriptRoot
$game = Split-Path $kit -Parent
$src = Join-Path $kit ("AC4Coop-{0}.ini" -f $Role.ToUpper())
$dst = Join-Path $game 'AC4Coop.ini'
if (Get-Process AC4BFSP -ErrorAction SilentlyContinue) { Write-Host 'Close the game first, then run this again.' -ForegroundColor Red; return }
if (Test-Path -LiteralPath $dst) {
  $same = (Get-FileHash -LiteralPath $dst).Hash -eq (Get-FileHash -LiteralPath $src).Hash
  if (-not $same) {
    $bak = "$dst.bak-$(Get-Date -Format yyyyMMdd-HHmmss)"
    Copy-Item -LiteralPath $dst -Destination $bak
    Write-Host "your old AC4Coop.ini is kept as $(Split-Path $bak -Leaf)"
  }
}
Copy-Item -LiteralPath $src -Destination $dst -Force
Write-Host "AC4Coop.ini is now the $Role's ($(Split-Path $src -Leaf))`n" -ForegroundColor Cyan
& (Join-Path $kit 'preflight.ps1') -Role $Role

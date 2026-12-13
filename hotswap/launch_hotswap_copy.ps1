# Starts the own hotswap test copy (D:\AC4-HOTSWAP\game\AC4BFSP.exe) directly from the exe, never via Steam.
# Refuses if ANY AC4 process is running (shared co-op copy, AC4-MAIN, integrator runs).
$ErrorActionPreference = 'Stop'
$exe = 'D:\AC4-HOTSWAP\game\AC4BFSP.exe'
$busy = Get-Process | Where-Object { $_.ProcessName -match '^(AC4BFSP|AC4BFMP)$' }
if ($busy) { $busy | ForEach-Object { Write-Host "running: pid $($_.Id) $($_.Path)" -ForegroundColor Red }; Write-Host 'Not launched.' -ForegroundColor Red; exit 2 }
Copy-Item "$PSScriptRoot\out\AC4Hotswap.asi", "$PSScriptRoot\AC4Hotswap.ini" 'D:\AC4-HOTSWAP\game\plugins\' -Force
$p = Start-Process -FilePath $exe -WorkingDirectory (Split-Path $exe) -PassThru
"started pid $($p.Id)"

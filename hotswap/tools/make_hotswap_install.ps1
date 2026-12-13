# Builds D:\AC4-HOTSWAP\game, an own test copy for the hotswap panel, from the graphics copy (a clean, co-op-free
# mirror of the Steam install; read only). Big data files (>= 1 MB) are hard links; the exes, dinput8.dll (ASI loader)
# and every small file are real copies, so nothing this copy writes (saves, ini, logs) reaches another copy.
# Re-runnable: existing entries are skipped. No plugin of another copy is taken (plugins\ is skipped).
param([string]$Src = "D:\AC4-GFX\game", [string]$Dst = "D:\AC4-HOTSWAP\game")
$ErrorActionPreference = 'Stop'
$skipName = '\.(log|txt|bak|dmp|i64|id0|id1|id2|nam|til|old|csv)$|\.asi$'
$skipDir  = '^(plugins|old)$'
$copyDirs = '^(save3dmgames)$'
$copyNotLink = '^(dinput8\.dll|AC4BFSP\.exe|AC4BFMP\.exe)$'
New-Item -ItemType Directory -Force $Dst | Out-Null
$n=0; $c=0
function Mirror($s, $d) {
  foreach ($it in Get-ChildItem -LiteralPath $s -Force) {
    $t = Join-Path $d $it.Name
    if ($it.PSIsContainer) {
      if ($it.Name -match $skipDir) { continue }
      if ($it.Name -match $copyDirs) { if (-not (Test-Path -LiteralPath $t)) { Copy-Item -LiteralPath $it.FullName $t -Recurse; $script:c++ }; continue }
      New-Item -ItemType Directory -Force $t | Out-Null
      Mirror $it.FullName $t
    } else {
      if ($it.Name -match $skipName) { continue }
      if (Test-Path -LiteralPath $t) { continue }
      if ($it.Name -match $copyNotLink -or $it.Length -lt 1MB) { Copy-Item -LiteralPath $it.FullName $t; $script:c++ }
      else { New-Item -ItemType HardLink -Path $t -Target $it.FullName | Out-Null; $script:n++ }
    }
  }
}
Mirror $Src $Dst
New-Item -ItemType Directory -Force (Join-Path $Dst 'plugins') | Out-Null
"hardlinks=$n copies=$c dst=$Dst"

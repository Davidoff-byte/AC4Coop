# S-anim (krys 2026-12-13: the partner's animation must be near 100 % identical): S-foot's two-copy rig (the pilot walks
# the host on the Dry Tortuga fort dock; nobody touches the games), the copy drive (NavReplica=0), then
# tools\anim_identity.py for both directions (owner log, viewer log). PASS iff S-link passes and the direction that
# watched the walked player judges PASS with the other not FAIL (INVALID = too little on-foot data), and
# tools\skin_judge.py (the drawn body's pose root stays on the entity, the ledge report of 2026-12-14) FAILs on neither log.
#   tools\scenarios\S-anim.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -GameDir D:\AC4-MOVESDK\game [-Minutes 6]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [int]$Minutes = 6,
  [string]$Out = $(Join-Path $env:TEMP 'sanim'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'foot_rig.ps1')`"", '-Repo', "`"$repo`"", '-Out', "`"$Out`"", '-WalkSec', ([math]::Max(120, $Minutes * 60 - 280))) -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -Set (Add-OldDefaults 'Coop.Avatar=2','Coop.NavReplica=0','Coop.PuppetRetarget=10','Coop.PuppetSkinDiag=1','Coop.FocusDiag=1')
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
Get-Content $rigLog -ErrorAction SilentlyContinue
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-foot FAIL (no S-link roles)'; return }
$h = $m.Matches[0].Groups[1].Value; $j = $m.Matches[0].Groups[2].Value
$la = Join-Path $GameDir "phase1_log_$h.txt"; $lb = Join-Path $GameDir "phase1_log_$j.txt"
$verdicts = foreach ($pair in @(@($la, $lb), @($lb, $la))) {
  $o = & py -3.14 (Join-Path $tools 'anim_identity.py') $pair[0] $pair[1]; $rc = $LASTEXITCODE
  "--- owner $($pair[0]) viewer $($pair[1])"; $o
  [pscustomobject]@{ Log = $pair[1]; Rc = $rc }
}
$skin = foreach ($p in @($la, $lb)) {
  $o = & py -3.14 (Join-Path $tools 'skin_judge.py') $p; $rc = $LASTEXITCODE
  "--- skin $p"; $o
  [pscustomobject]@{ Log = $p; Rc = $rc }
}
$skin | Where-Object { $_ -is [string] }
$verdicts | Where-Object { $_ -is [string] }
$rcs = @($verdicts | Where-Object { $_ -isnot [string] } | ForEach-Object { $_.Rc })
$link2 = [bool]($link | Select-String '^S-link PASS')
$skinRcs = @($skin | Where-Object { $_ -isnot [string] } | ForEach-Object { $_.Rc })
$pass = $link2 -and ($rcs -contains 0) -and -not ($rcs -contains 1) -and -not ($skinRcs -contains 1)
"S-anim " + $(if ($pass) { 'PASS' } else { 'FAIL' }) + " (link=$link2 identity rc=$($rcs -join ',') skin rc=$($skinRcs -join ','))"

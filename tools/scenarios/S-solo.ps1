# S-solo (docs/v2/ARCHITECTURE.md s9, phase 1 exit "Python peer solo tests"): one game copy against tools\v2peer.py.
#   -Role host: the game hosts (Mode=host, LocalPort 47801), v2peer joins 127.0.0.1:47801
#   -Role join: v2peer hosts on 47801, the game joins (Mode=join, PeerIP 127.0.0.1, PeerPort 47801)
# PASS iff S-boot with one copy passes (B1-B5), v2peer prints PASS (joined, 0 recovered link drops, the game's beats
# complete and in order, presence records in every 5 s window), and the game log has:
#   P1 "[Net] peer <n> joined" (host role: peer 1; join role: peer 0)
#   P2 0 recovered link drops ("[Net] link down" followed by "[Net] link up" for the same peer)
#   P3 a final "[Stats] presence" with beatGaps=0 and beatsIn >= v2peer's beatsOut - 6
#   tools\scenarios\S-solo.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -Role host [-Minutes 5] [-Loss 0.02]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][ValidateSet('host', 'join')][string]$Role,
  [int]$Minutes = 5,
  [double]$Loss = 0.0,
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$peerOut = Join-Path $env:TEMP "s_solo_v2peer_$PID.txt"
# v2peer ends 30 s before S-boot closes the game, so the game sees the peer leave (a drop that never recovers).
$dur = [math]::Max(60, $Minutes * 60 - 30)
$peerArgs = @('-3.14', "`"$(Join-Path $tools 'v2peer.py')`"", '--duration', $dur, '--loss', $Loss)
$peerArgs += if ($Role -eq 'host') { @('--join', '127.0.0.1:47801') } else { @('--host', '--port', '47801') }
$peer = Start-Process py -ArgumentList $peerArgs -RedirectStandardOutput $peerOut -NoNewWindow -PassThru
$set = if ($Role -eq 'host') { @('Net.Mode=host', 'Net.LocalPort=47801') } else { @('Net.Mode=join', 'Net.PeerIP=127.0.0.1', 'Net.PeerPort=47801') }
try {
  $boot = & (Join-Path $here 'S-boot.ps1') -Asi $Asi -Ini $Ini -Set (Add-OldDefaults $set) -Copies 1 -Minutes $Minutes -GameDir $GameDir
} finally {
  if (-not $peer.WaitForExit(60000)) { $peer | Stop-Process -Force }
}
$boot
$peerLines = @(Get-Content $peerOut -ErrorAction SilentlyContinue)
$peerLines | Select-Object -Last 4
$m = $boot | Select-String '^copies: (\d+)' | Select-Object -First 1
$id = if ($m) { $m.Matches[0].Groups[1].Value } else { '' }
$lines = if ($id -and (Test-Path (Join-Path $GameDir "phase1_log_$id.txt"))) { @(Get-Content (Join-Path $GameDir "phase1_log_$id.txt")) } else { @() }
$want = if ($Role -eq 'host') { 1 } else { 0 }
$r = [ordered]@{}
$r.Boot = [bool]($boot | Select-String '^S-boot PASS')
$r.Peer = [bool]($peerLines | Select-String '^v2peer PASS')
$r.P1 = [bool]($lines | Select-String "\[Net\] peer $want joined")
$pending = @{}; $rec = 0
foreach ($ln in ($lines | Select-String '\[Net\] link (down|up) peer (\d+)')) {
  $p = $ln.Matches[0].Groups[2].Value
  if ($ln.Matches[0].Groups[1].Value -eq 'down') { $pending[$p] = $true } elseif ($pending[$p]) { $rec++; $pending[$p] = $false }
}
$r.P2 = $rec -eq 0
$lastP = $lines | Select-String '\[Stats\] presence .*beatsIn=(\d+) beatGaps=(\d+)' | Select-Object -Last 1
$peerOutBeats = ($peerLines | Select-String 'beatsOut=(\d+)' | Select-Object -Last 1)
$r.P3 = $lastP -and $peerOutBeats -and [int]$lastP.Matches[0].Groups[2].Value -eq 0 -and
        [int]$lastP.Matches[0].Groups[1].Value -ge [int]$peerOutBeats.Matches[0].Groups[1].Value - 6
"game $id last presence: $(if ($lastP) { $lastP.Line.Trim() }); recovered drops $rec"
"S-solo $Role L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
"S-solo $Role " + $(if ($r.Values -contains $false) { 'FAIL' } else { 'PASS' })

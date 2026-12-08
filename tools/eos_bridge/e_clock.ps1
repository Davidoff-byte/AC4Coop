# K1 (docs/v2/design/eos-core.md, "The clock bias through the bridge"): the bridge's one-way delays on one PC, no game.
#   host bridge (game = clock_probe.py echo) <- EOS P2P -> fresh-identity guest bridge joined by code (game = clock_probe.py ping)
# Prints clock_probe's K1 line: one-way medians each way, rtt, and the NTP offset's mean / p95 (raw and PeerClock's pick).
#   tools\eos_bridge\e_clock.ps1 -Bridge <dir with eos_bridge.exe> -Relay allow|force [-Count 600]
param([Parameter(Mandatory)][string]$Bridge, [ValidateSet('allow', 'force')][string]$Relay = 'allow', [int]$Count = 600,
      [string]$Ini = 'local\eos.ini', [string]$Out = '')
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path (Split-Path $MyInvocation.MyCommand.Path))
Set-Location $repo
$exe = (Resolve-Path (Join-Path $Bridge 'eos_bridge.exe')).Path; $Ini = (Resolve-Path $Ini).Path
$probe = Join-Path $repo 'tools\eos_bridge\clock_probe.py'
$sha = (Get-FileHash $exe -Algorithm SHA256).Hash.Substring(0, 8).ToLower()
if (-not $Out) { $Out = Join-Path $env:TEMP "eos_kclock_${sha}_$Relay" }   # one folder per bridge and relay mode
New-Item -ItemType Directory -Force $Out | Out-Null
Get-ChildItem $Out -File -ErrorAction SilentlyContinue | Remove-Item -Force
"bridge $sha relay=$Relay count=$Count"
$keep = @()
function Start-Bridge($tag, [string[]]$argList) {
    $ph = Start-Process powershell -ArgumentList '-NoProfile', '-Command', 'Start-Sleep 900' -WindowStyle Hidden -PassThru
    $script:keep += $ph
    $all = @($argList + @('--ini', $Ini, '--relay', $Relay, '--status', (Join-Path $Out "$tag.status"), '--parent', $ph.Id)) |
        ForEach-Object { $x = "$_"; if ($x -match ' ' -and $x -notmatch '^".*"$') { '"' + $x + '"' } else { $x } }
    Start-Process $exe -ArgumentList $all -RedirectStandardOutput (Join-Path $Out "$tag.log") -RedirectStandardError (Join-Path $Out "$tag.err") -WindowStyle Hidden -PassThru | Out-Null
}
function Status($tag) { $f = Join-Path $Out "$tag.status"; if (Test-Path $f) { (Get-Content $f -Raw).Trim() } else { '' } }
function Wait-State($tag, [string]$pattern, [int]$sec) {
    $end = (Get-Date).AddSeconds($sec)
    while ((Get-Date) -lt $end) { $s = Status $tag; if ($s -match $pattern) { return $s }; Start-Sleep -Milliseconds 300 }
    return (Status $tag)
}
function Field($s, $k) { if ($s -match "(^| )$k=(\S+)") { $Matches[2] } else { '' } }
$echo = $null
try {
    Start-Bridge 'host' @('host', '--name', "K1 $(Get-Random -Maximum 99999)", '--players', '2', '--private', '--cache', 'k1h', '--game-port', '47811')
    $hs = Wait-State 'host' 'state=hosting' 60
    "host: $hs"
    if ($hs -notmatch 'state=hosting') { throw 'host bridge did not reach hosting' }
    $echo = Start-Process py -ArgumentList '-3.14', "`"$probe`"", 'echo', '--game-port', '47811', '--seconds', ([int]($Count / 10) + 120) -RedirectStandardOutput (Join-Path $Out 'echo.log') -WindowStyle Hidden -PassThru
    Start-Bridge 'guest' @('join', '--code', (Field $hs 'code'), '--fresh-identity', '--cache', 'k1g', '--bridge-port', '47990')
    $gs = Wait-State 'guest' 'state=connected' 60
    "guest: $gs"
    if ($gs -notmatch 'state=connected') { throw 'guest bridge did not connect' }
    Start-Sleep 3
    & py -3.14 $probe ping --bridge-port 47990 --local-port 47991 --count $Count --csv (Join-Path $Out "k1_${sha}_$Relay.csv")
    "host link: $(Field (Status 'host') 'link')  guest link: $(Field (Status 'guest') 'link')"
} finally {
    foreach ($k in $keep) { if (-not $k.HasExited) { $k | Stop-Process -Force -ErrorAction SilentlyContinue } }
    if ($echo -and -not $echo.HasExited) { $echo | Stop-Process -Force -ErrorAction SilentlyContinue }
    Start-Sleep 5
    Get-Process eos_bridge -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe } | Stop-Process -Force -ErrorAction SilentlyContinue
}

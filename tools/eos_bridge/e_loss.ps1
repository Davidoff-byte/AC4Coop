# K2 (docs/v2/design/eos-core.md, "Relay loss"): what drives packet loss on the EOS path, on one PC, no game.
#   host bridge (--echo) <- EOS P2P -> fresh-identity guest bridge joined by code <- udp_probe.py --sweep
# Prints the probe's per-mix loss and loss-run shape, then each bridge's last [stats] line (interrupts, queueFull,
# queue peaks, rxGapMaxMs) and the per-direction loss from the bridges' own counters.
#   tools\eos_bridge\e_loss.ps1 -Bridge <dir with eos_bridge.exe> -Relay allow|force
param([Parameter(Mandatory)][string]$Bridge, [ValidateSet('allow', 'force')][string]$Relay = 'force', [ValidateSet(0, 1, 2)][int]$Redundant = 0, [string]$Mix = "", [int]$Seconds = 60,
      [string]$Ini = 'local\eos.ini', [string]$Out = '', [string[]]$HostArgs = @(), [string[]]$GuestArgs = @())
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path (Split-Path $MyInvocation.MyCommand.Path))
Set-Location $repo
$exe = (Resolve-Path (Join-Path $Bridge 'eos_bridge.exe')).Path; $Ini = (Resolve-Path $Ini).Path
$probe = Join-Path $repo 'tools\eos_bridge\udp_probe.py'
$sha = (Get-FileHash $exe -Algorithm SHA256).Hash.Substring(0, 8).ToLower()
if (-not $Out) { $Out = Join-Path $env:TEMP "eos_kloss_${sha}_${Relay}_r${Redundant}_$(Get-Date -Format HHmmss)" }
New-Item -ItemType Directory -Force $Out | Out-Null
"bridge $sha relay=$Relay redundant=$Redundant out=$Out"
$keep = @()
function Start-Bridge($tag, [string[]]$argList) {
    $ph = Start-Process powershell -ArgumentList '-NoProfile', '-Command', 'Start-Sleep 1200' -WindowStyle Hidden -PassThru
    $script:keep += $ph
    $all = @($argList + @('--ini', $Ini, '--relay', $Relay, '--redundant', $Redundant, '--status', (Join-Path $Out "$tag.status"), '--parent', $ph.Id)) |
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
function LastStats($tag) { (Get-Content (Join-Path $Out "$tag.log") | Where-Object { $_ -like '`[stats`]*' } | Select-Object -Last 1) }
try {
    Start-Bridge 'host' (@('host', '--echo', '--name', "K2 $(Get-Random -Maximum 99999)", '--players', '2', '--private', '--cache', 'k2h', '--game-port', '47811') + $HostArgs)
    $hs = Wait-State 'host' 'state=hosting' 60
    "host: $hs"
    if ($hs -notmatch 'state=hosting') { throw 'host bridge did not reach hosting' }
    Start-Bridge 'guest' (@('join', '--code', (Field $hs 'code'), '--fresh-identity', '--cache', 'k2g', '--bridge-port', '47990') + $GuestArgs)
    $gs = Wait-State 'guest' 'state=connected' 60
    "guest: $gs"
    if ($gs -notmatch 'state=connected') { throw 'guest bridge did not connect' }
    Start-Sleep 3
    $pargs = @(if ($Mix) { "--mix", $Mix, "--seconds", $Seconds } else { "--sweep" })   # @(): one element stays an array (splatting a string passes its characters)
    & py -3.14 $probe @pargs --bridge-port 47990 --game-port 47991 2>&1 | Tee-Object -FilePath (Join-Path $Out 'probe.txt')
    Start-Sleep 7   # one more 5 s stats line on both bridges after the last packet
    "host link: $(Field (Status 'host') 'link')  guest link: $(Field (Status 'guest') 'link')"
    $h = LastStats 'host'; $g = LastStats 'guest'
    "host  $h"; "guest $g"
    if ($Redundant) { foreach ($t in 'host', 'guest') { "$t " + (Get-Content (Join-Path $Out "$t.log") | Where-Object { $_ -like '`[red`]*' } | Select-Object -Last 1) }
        "handshake lines: host $((Select-String -Path (Join-Path $Out 'host.log') -Pattern 'redundancy capable').Count)  guest $((Select-String -Path (Join-Path $Out 'guest.log') -Pattern 'redundancy capable').Count)" }
    $n = { param($s, $k) [double](Field $s $k) }
    $gOut = & $n $g 'p2pOut'; $hIn = & $n $h 'p2pIn'; $hOut = & $n $h 'p2pOut'; $gIn = & $n $g 'p2pIn'
    if ($gOut -gt 0 -and $hOut -gt 0) {
        "guest->host lost {0} of {1} ({2:N2} %)   host->guest lost {3} of {4} ({5:N2} %)" -f ($gOut - $hIn), $gOut, (100 * ($gOut - $hIn) / $gOut), ($hOut - $gIn), $hOut, (100 * ($hOut - $gIn) / $hOut)
    }
    foreach ($t in 'host', 'guest') { Select-String -Path (Join-Path $Out "$t.log") -Pattern '^\[jam\]|closed \(reason|: (RELAYED|DIRECT) \(|left \(' | ForEach-Object { "$t> $($_.Line)" } }
    "interrupt lines: host $((Select-String -Path (Join-Path $Out 'host.log') -Pattern 'interrupted').Count)  guest $((Select-String -Path (Join-Path $Out 'guest.log') -Pattern 'interrupted').Count)"
} finally {
    foreach ($k in $keep) { if (-not $k.HasExited) { $k | Stop-Process -Force -ErrorAction SilentlyContinue } }
    Start-Sleep 5
    Get-Process eos_bridge -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe } | Stop-Process -Force -ErrorAction SilentlyContinue
}

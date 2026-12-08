# E1 (docs/v2/design/eos-core.md): the v2 EOS bridge alone, no game, one PC. Pre-registered in the design before any run.
#   host (--echo, players 2) -> list shows it (NAME, VER) -> guest A joins by lobby id (fresh identity) + udp_probe --e1
#   -> A leaves -> guest B joins by code (fresh identity) + udp_probe --e1 -> guest C joins by code while B is in: refused full.
# PASS iff every check holds. Run once per relay mode: tools\eos_bridge\e1.ps1 -Relay allow ; then -Relay force.
param([ValidateSet('allow', 'force')][string]$Relay = 'allow',
      [string]$Bridge = 'bin\v2\eos\eos_bridge.exe', [string]$Ini = 'local\eos.ini', [string]$Out = (Join-Path $env:TEMP 'eos_e1'))
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path (Split-Path $MyInvocation.MyCommand.Path))
Set-Location $repo
$Bridge = (Resolve-Path $Bridge).Path; $Ini = (Resolve-Path $Ini).Path
New-Item -ItemType Directory -Force $Out | Out-Null
Get-ChildItem $Out -File -ErrorAction SilentlyContinue | Remove-Item -Force
$probe = Join-Path $repo 'tools\eos_bridge\udp_probe.py'
$keep = @()   # placeholder processes: a bridge given --parent <pid> exits cleanly (leaves its lobby) when that process ends
function Start-Bridge($tag, [string[]]$argList) {
    $ph = Start-Process powershell -ArgumentList '-NoProfile', '-Command', 'Start-Sleep 900' -WindowStyle Hidden -PassThru
    $script:keep += $ph
    $all = @($argList + @('--ini', $Ini, '--relay', $Relay, '--status', (Join-Path $Out "$tag.status"), '--parent', $ph.Id)) |
        ForEach-Object { $x = "$_"; if ($x -match ' ' -and $x -notmatch '^".*"$') { '"' + $x + '"' } else { $x } }   # Start-Process joins with spaces
    $p = Start-Process $Bridge -ArgumentList $all -RedirectStandardOutput (Join-Path $Out "$tag.log") -RedirectStandardError (Join-Path $Out "$tag.err") -WindowStyle Hidden -PassThru
    [pscustomobject]@{ Tag = $tag; Proc = $p; Parent = $ph }
}
function Stop-Bridge($b) { if (-not $b.Parent.HasExited) { $b.Parent | Stop-Process -Force }; if (-not $b.Proc.WaitForExit(15000)) { $b.Proc | Stop-Process -Force } }
function Status($tag) { $f = Join-Path $Out "$tag.status"; if (Test-Path $f) { (Get-Content $f -Raw).Trim() } else { '' } }
function Wait-State($tag, [string]$pattern, [int]$sec) {
    $end = (Get-Date).AddSeconds($sec)
    while ((Get-Date) -lt $end) { $s = Status $tag; if ($s -match $pattern) { return $s }; Start-Sleep -Milliseconds 300 }
    return (Status $tag)
}
function Field($s, $k) { if ($s -match "(^| )$k=(\S+)") { $Matches[2] } else { '' } }
$checks = [ordered]@{}
$name = "E1 test $(Get-Random -Maximum 99999)"
try {
    $h = Start-Bridge 'host' @('host', '--name', $name, '--players', '2', '--echo', '--cache', 'e1h')
    $hs = Wait-State 'host' 'state=hosting' 60
    $checks['H hosting'] = $hs -match 'state=hosting'
    $lobby = Field $hs 'lobby'; $code = Field $hs 'code'
    "host: $hs"

    $list = Join-Path $Out 'list.txt'
    # amendment 1 (after run 2, before run 3): a new lobby reaches EOS search ~20 s after it is made; retry for 30 s (Refresh)
    $row = @(); $tries = 0; $endL = (Get-Date).AddSeconds(30)
    while ($row.Count -eq 0 -and (Get-Date) -lt $endL) {
        $tries++
        & $Bridge list --out $list --ini $Ini --cache e1l *> (Join-Path $Out 'list.log')
        $row = @(Get-Content $list -ErrorAction SilentlyContinue | Where-Object { $_ -like "L`t$lobby`t*" })
        if ($row.Count -eq 0) { Start-Sleep 3 }
    }
    "list tries: $tries"
    $checks['L listed with NAME and VER'] = $row.Count -eq 1 -and ($row[0] -split "`t")[2] -eq $name -and ($row[0] -split "`t")[6] -ne ''
    "list: $(Get-Content $list -ErrorAction SilentlyContinue | Measure-Object -Line | Select-Object -Expand Lines) lines; ours: $($row -join ' | ')"

    $a = Start-Bridge 'guestA' @('join', '--lobby', $lobby, '--fresh-identity', '--cache', 'e1a', '--bridge-port', '47990')
    $as = Wait-State 'guestA' 'state=connected' 60
    $checks['A connected by lobby id'] = $as -match 'state=connected'
    "guest A: $as"
    $pa = & py -3.14 $probe --e1 --bridge-port 47990 --game-port 47991 2>&1; $pa
    $checks['A probe E1'] = ($pa -join "`n") -match 'E1 VERDICT: PASS'
    Stop-Bridge $a
    Start-Sleep 3

    $b = Start-Bridge 'guestB' @('join', '--code', $code, '--fresh-identity', '--cache', 'e1b', '--bridge-port', '47992')
    $bs = Wait-State 'guestB' 'state=connected' 60
    $checks['B connected by code'] = $bs -match 'state=connected'
    "guest B: $bs"
    $pb = & py -3.14 $probe --e1 --bridge-port 47992 --game-port 47993 2>&1; $pb
    $checks['B probe E1'] = ($pb -join "`n") -match 'E1 VERDICT: PASS'

    $c = Start-Bridge 'guestC' @('join', '--code', $code, '--fresh-identity', '--cache', 'e1c', '--bridge-port', '47994')
    $cs = Wait-State 'guestC' 'state=failed-full' 45
    $checks['C refused full'] = $cs -match 'state=failed-full'
    "guest C: $cs"
    Stop-Bridge $c; Stop-Bridge $b
    $tooBig = @(Select-String -Path (Join-Path $Out 'guestA.log'), (Join-Path $Out 'guestB.log') -Pattern 'tooBig=([1-9]\d*)')
    $checks['T 1171 B counted tooBig'] = $tooBig.Count -gt 0
} finally {
    foreach ($k in $keep) { if (-not $k.HasExited) { $k | Stop-Process -Force -ErrorAction SilentlyContinue } }
    Start-Sleep 5
    Get-Process eos_bridge -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $Bridge } | Stop-Process -Force -ErrorAction SilentlyContinue
}
$links = Select-String -Path (Join-Path $Out '*.log') -Pattern 'connection with .*: (DIRECT|RELAYED)' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Matches[0].Groups[1].Value)" }
"links: $($links -join ', ')"
$checks.GetEnumerator() | ForEach-Object { "{0,-30} {1}" -f $_.Key, $_.Value }
$ok = -not ($checks.Values -contains $false)
"E1 relay=$Relay $(if ($ok) { 'PASS' } else { 'FAIL' })"

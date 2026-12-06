# AC4Coop two-machine kit: read-only checks of this PC's install. Writes AC4Coop-2pc\preflight.txt.
# It changes nothing: no files, no firewall, no network. Run by the 2PC-1-/2PC-2- HOST / GUEST .bat files, or alone.
param([string]$Role = '')
$ErrorActionPreference = 'Continue'
$kit = $PSScriptRoot
$game = Split-Path $kit -Parent
$out = New-Object System.Collections.Generic.List[string]
$bad = 0; $warn = 0
function Say($level, $text) {
  $line = "{0,-4} {1}" -f $level, $text
  $out.Add($line)
  $color = switch ($level) { 'OK' { 'Green' } 'WARN' { 'Yellow' } 'FAIL' { 'Red' } default { 'Gray' } }
  Write-Host $line -ForegroundColor $color
  if ($level -eq 'FAIL') { $script:bad++ } elseif ($level -eq 'WARN') { $script:warn++ }
}
function Sha($p) { (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLower() }

Say 'INFO' "AC4Coop two-machine preflight $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')  role=$Role"
Say 'INFO' "game folder: $game"
$kitInfo = @{}
if (Test-Path -LiteralPath (Join-Path $kit 'kit.txt')) {
  foreach ($l in Get-Content -LiteralPath (Join-Path $kit 'kit.txt')) { if ($l -match '^(\w+)=(.*)$') { $kitInfo[$Matches[1]] = $Matches[2] } }
  Say 'INFO' "kit: commit $($kitInfo.commit), asi $($kitInfo.asi.Substring(0, 16))"
}

# 1 the game
$exe = Join-Path $game 'AC4BFSP.exe'
if (-not (Test-Path -LiteralPath $exe)) {
  Say 'FAIL' "AC4BFSP.exe is not in $game - unzip the kit into the game folder (the folder with AC4BFSP.exe)"
} else {
  $h = Sha $exe
  $known = @()
  $kb = Join-Path $game 'known_builds.txt'
  if (Test-Path -LiteralPath $kb) { $known = @(Get-Content -LiteralPath $kb | Where-Object { $_ -match '^[0-9a-fA-F]{64}\s' } | ForEach-Object { ($_ -split '\s+')[0].ToLower() }) }
  if ($known -contains $h) { Say 'OK' "game build known (AC4BFSP.exe sha256 $($h.Substring(0, 16)))" }
  else { Say 'FAIL' "game build NOT known: AC4BFSP.exe sha256 $h - the mod will not patch this build; send preflight.txt to the owner" }
}

# 2 the mod files
$asi = Join-Path $game 'AC4Coop.asi'
if (-not (Test-Path -LiteralPath $asi)) { Say 'FAIL' 'AC4Coop.asi missing in the game folder' }
else {
  $ah = Sha $asi
  if ($kitInfo.asi -and $ah -ne $kitInfo.asi) { Say 'FAIL' "AC4Coop.asi is not this kit's ($($ah.Substring(0, 16)) vs $($kitInfo.asi.Substring(0, 16))): unzip the kit again" }
  else { Say 'OK' "AC4Coop.asi $($ah.Substring(0, 16))" }
}
$loader = Join-Path $game 'dinput8.dll'
if (-not (Test-Path -LiteralPath $loader)) { Say 'FAIL' 'dinput8.dll (the ASI loader) missing in the game folder' }
else {
  $prod = (Get-Item -LiteralPath $loader).VersionInfo.ProductName
  if ($prod -match 'ASI.Loader') { Say 'OK' "dinput8.dll is $prod" } else { Say 'FAIL' "dinput8.dll is '$prod', not the Ultimate ASI Loader: unzip the kit again" }
}
$others = @(Get-ChildItem -LiteralPath $game -Filter '*.asi' -ErrorAction SilentlyContinue | Where-Object Name -ne 'AC4Coop.asi')
if ($others.Count) { Say 'WARN' "other ASI mods in the game folder: $($others.Name -join ', ') (move them out for this test)" }
$hooks = @('dxgi.dll', 'd3d11.dll', 'd3d9.dll', 'version.dll', 'winmm.dll', 'xinput1_3.dll', 'dsound.dll') | Where-Object { Test-Path -LiteralPath (Join-Path $game $_) }
if ($hooks) { Say 'WARN' "other proxy DLLs in the game folder (ReShade, overlays, other loaders?): $($hooks -join ', ')" }

# 3 the ini
$ini = Join-Path $game 'AC4Coop.ini'
if (-not (Test-Path -LiteralPath $ini)) { Say 'FAIL' 'AC4Coop.ini missing: run 2PC-1-HOST.bat or 2PC-1-GUEST.bat' }
else {
  $sec = ''; $net = @{}
  foreach ($l in Get-Content -LiteralPath $ini) {
    if ($l -match '^\s*\[(.+)\]') { $sec = $Matches[1] } elseif ($sec -eq 'Net' -and $l -match '^\s*(\w+)\s*=\s*(.*?)\s*$') { $net[$Matches[1]] = $Matches[2] }
  }
  $mode = $net.Mode
  if ($Role -and $mode -ne $Role.Replace('guest', 'join')) { Say 'FAIL' "AC4Coop.ini [Net] Mode=$mode, expected $($Role.Replace('guest', 'join'))" }
  elseif ($mode -notin 'host', 'join') { Say 'FAIL' "AC4Coop.ini [Net] Mode=${mode}: run 2PC-1-HOST.bat or 2PC-1-GUEST.bat" }
  else { Say 'OK' "AC4Coop.ini [Net] Mode=$mode$(if ($mode -eq 'host') { ", LocalPort=$($net.LocalPort), Upnp=$($net.Upnp)" } elseif ($net.JoinCode) { ", JoinCode=$($net.JoinCode)" } else { ' (join with F8)' })" }
}

# 4 Windows Firewall (read only)
if (Test-Path -LiteralPath $exe) {
  try {
    $rules = @(Get-NetFirewallApplicationFilter -ErrorAction Stop | Where-Object { $_.Program -and ([Environment]::ExpandEnvironmentVariables($_.Program) -ieq $exe) } | Get-NetFirewallRule -ErrorAction SilentlyContinue)
    $inb = @($rules | Where-Object { $_.Direction -eq 'Inbound' -and $_.Enabled -eq 'True' })
    $block = @($inb | Where-Object Action -eq 'Block')
    $allow = @($inb | Where-Object Action -eq 'Allow')
    foreach ($r in $rules) { Say 'INFO' "firewall rule '$($r.DisplayName)' $($r.Direction) $($r.Action) enabled=$($r.Enabled) profile=$($r.Profile)" }
    if ($block.Count) {
      Say 'WARN' "Windows Firewall BLOCKS AC4BFSP.exe inbound ($($block.Count) rule(s)): the partner's packets may not arrive. Fix: TWO-MACHINE-TEST.txt, 'Firewall'"
    } elseif (-not $allow.Count) {
      Say 'WARN' 'no firewall rule for AC4BFSP.exe yet: when Windows asks at the first start, click "Allow access"'
    } else { Say 'OK' "firewall allows AC4BFSP.exe inbound ($($allow.Count) rule(s))" }
  } catch { Say 'WARN' "could not read the firewall rules: $($_.Exception.Message)" }
}

# 5 network
try {
  foreach ($p in @(Get-NetConnectionProfile -ErrorAction Stop)) { Say 'INFO' "network '$($p.Name)' on $($p.InterfaceAlias): $($p.NetworkCategory), IPv4 $($p.IPv4Connectivity)" }
} catch { Say 'INFO' 'network profile unknown' }
$vpnPat = 'VPN|TAP|WireGuard|Tailscale|ZeroTier|Hamachi|OpenVPN|Proton|Nord|Mullvad|Surfshark|Express'
$vpn = @(Get-NetAdapter -ErrorAction SilentlyContinue | Where-Object { $_.Status -eq 'Up' -and ($_.InterfaceDescription -match $vpnPat -or $_.Name -match $vpnPat) })
# Which adapter carries internet traffic (the one the game's socket, UPnP and STUN use): the route Windows picks to 8.8.8.8.
$via = $null
try { $via = Find-NetRoute -RemoteIPAddress 8.8.8.8 -ErrorAction Stop | Where-Object InterfaceAlias | Select-Object -First 1 } catch {}
if ($via) {
  $ad = Get-NetAdapter -InterfaceIndex $via.InterfaceIndex -ErrorAction SilentlyContinue
  $isVpn = $ad -and ($ad.InterfaceDescription -match $vpnPat -or $ad.Name -match $vpnPat)
  if ($isVpn -and $Role -eq 'host') { Say 'FAIL' "your internet goes through the VPN '$($via.InterfaceAlias)': a guest cannot reach a host behind it. Disconnect the VPN for this test (or let the other player host)" }
  elseif ($isVpn) { Say 'WARN' "your internet goes through the VPN '$($via.InterfaceAlias)': disconnect it for this test if the join fails" }
  else { Say 'OK' "internet goes through '$($via.InterfaceAlias)'" }
}
if ($vpn) { Say 'WARN' "VPN-like adapters are up: $($vpn.Name -join ', ') - turn them off for this test unless both of you use the same one" }
if ($Role -eq 'host') {
  $port = if ($net -and $net.LocalPort) { [int]$net.LocalPort } else { 47801 }
  $busy = @(Get-NetUDPEndpoint -LocalPort $port -ErrorAction SilentlyContinue)
  if ($busy) { Say 'WARN' "UDP port $port is already in use (pid $($busy.OwningProcess -join ',')): close that program or the game" } else { Say 'OK' "UDP port $port is free" }
}
if (Get-Process AC4BFSP -ErrorAction SilentlyContinue) { Say 'WARN' 'the game is running: close it, then start it again after this check' }

Say 'INFO' "result: $bad FAIL, $warn WARN"
[IO.File]::WriteAllLines((Join-Path $kit 'preflight.txt'), [string[]]$out)
if ($bad) { Write-Host "`nFix the FAIL lines first. preflight.txt is in AC4Coop-2pc\ - send it to the owner if unsure." -ForegroundColor Red }
elseif ($warn) { Write-Host "`nReady, with warnings above. See TWO-MACHINE-TEST.txt." -ForegroundColor Yellow }
else { Write-Host "`nReady." -ForegroundColor Green }

# AC4Coop two-machine kit: show the connection lines of the newest game log (the host's code and verdict, the join, the
# link). Read only. Run it while the game is running (alt-tab) or after.
$game = Split-Path $PSScriptRoot -Parent
$log = Get-ChildItem -LiteralPath $game -Filter 'phase1_log_*.txt' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $log) { Write-Host 'No game log yet: start the game and get into the world first.' -ForegroundColor Yellow; return }
Write-Host "log $($log.Name) (written $($log.LastWriteTime))`n"
$lines = @(Get-Content -LiteralPath $log.FullName | Where-Object { $_ -match '\[Lobby\]|\[Net\] (host:|join:|peer|link|bind)|UNKNOWN_BUILD' })
$lines | Select-Object -Last 40 | ForEach-Object { $_ -replace '^\s*[\d.]+\s+\d+\s+', '' }
$v = $lines | Select-String 'host verdict=(\w+)' | Select-Object -Last 1
if ($v) {
  $verdict = $v.Matches[0].Groups[1].Value
  $msg = switch ($verdict) {
    'OK' { 'friends can join with the code' } 'PUBLIC' { 'friends can join with the code' }
    'NO_UPNP' { 'the router did not open the port: forward UDP 47801 to this PC, or let the other player host' }
    'DOUBLE_NAT' { 'two routers in a row: friends outside probably cannot join; let the other player host' }
    'CGNAT' { 'your provider shares your internet address: friends cannot join; let the other player host' }
    'NO_STUN' { 'the internet address is unknown (a VPN connected on this PC?): disconnect the VPN, or let the other player host' }
    default { '' }
  }
  Write-Host "`nhost verdict: $verdict - $msg" -ForegroundColor $(if ($verdict -in 'OK', 'PUBLIC') { 'Green' } else { 'Yellow' })
}
if ($lines -match '\[Net\] peer \d+ joined') { Write-Host 'connected: the partner joined' -ForegroundColor Green }

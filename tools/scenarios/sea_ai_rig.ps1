# S-sea-ai choreography (phase 4a, beside S-link), Havana boot save. Written 2026-11-30, before its first run:
#   0  both copies fast travel to the sea point north of Havana (tools\sea_route.ps1, about 35 s; one retry for a copy
#      that is not at sea); both stand at their own Jackdaw's helm at the same spot
#   W  60 s warm-up (bindings settle)
#   S  240 s idle at the helm, measured
# Prints "at sea host|guest: yes|no", "phase S at ... guestLogLine N hostLogLine M", "phase E at ...".
param([Parameter(Mandatory)][string]$Repo, [int]$GuestFirst = 0)
$tools = Join-Path $Repo 'tools'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'
$deadline = (Get-Date).AddMinutes(8)
$ps = @()
while ((Get-Date) -lt $deadline) {
  $ps = @(Get-Process AC4BFSP -ErrorAction SilentlyContinue | Sort-Object StartTime)
  if ($ps.Count -eq 2) {
    $inw = @($ps | Where-Object { $l = Join-Path $gd "phase1_log_$($_.Id).txt"; (Test-Path $l) -and (Select-String -Path $l -SimpleMatch '[Tick] in world' -Quiet) })
    if ($inw.Count -eq 2) { break }
  }
  Start-Sleep 3
}
if ($ps.Count -ne 2) { "sea_ai_rig: no two copies in the world"; Set-Content $stopFile "sea_ai_rig: no two copies"; return }
Start-Sleep 15
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"sea_ai_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
function LogLines($id) { @(Get-Content (Join-Path $gd "phase1_log_$id.txt")).Count }
# Run 1 (2026-11-30): the host's BACK never opened the map (its frame: still on the dock) while the guest's did. A short
# stick nudge first, so a copy that last saw keyboard/mouse switches to the pad (UNVERIFIED cause); pad counters around it.
$pilotPy = Join-Path $tools 'pilot.py'
foreach ($id in $hostId, $guestId) {
  "  pad $id before: $((& py -3.14 $pilotPy --pid $id status 2>&1 | Select-String 'pad index') -join ' ')"
  & py -3.14 $pilotPy --pid $id stick 0 0.3 --sec 0.4 2>&1 | Out-Null; Start-Sleep 1
  "  pad $id after nudge: $((& py -3.14 $pilotPy --pid $id status 2>&1 | Select-String 'pad index') -join ' ')"
}
# v3 (2026-11-30, after run 3: in every run exactly one copy ignored pad BACK; UNVERIFIED that it is the window with the
# OS focus): the guest's window is activated first, so the host (whose helm the naval traffic needs) is the background one.
try { Add-Type -AssemblyName Microsoft.VisualBasic; [Microsoft.VisualBasic.Interaction]::AppActivate($guestId); "  activated the guest's window" } catch { "  activate failed: $($_.Exception.Message)" }
Start-Sleep 2
# v4 (2026-11-30, after run 7: the guest's BACK was ignored on both tries, frame still on the dock, so it went into the water
# and had no naval traffic to learn ship specs from; ShipReplay then has an empty library): up to 2 retries per missing
# copy, each one alone, after activating that copy's window and tapping B twice (closes a menu or prompt, UNVERIFIED cause).
function Retry-Route([int[]]$ids) {
  $miss = @($ids)
  for ($try = 1; $try -le 2 -and $miss.Count; ++$try) {
    $next = @()
    foreach ($id in $miss) {
      "  retry $try for $id"
      try { [Microsoft.VisualBasic.Interaction]::AppActivate($id) } catch { "  activate $id failed: $($_.Exception.Message)" }
      Start-Sleep 1
      foreach ($k in 1, 2) { & py -3.14 $pilotPy --pid $id tap B --sec 0.15 2>&1 | Out-Null; Start-Sleep 1 }
      $r = @(& (Join-Path $tools 'sea_route.ps1') $id 2>&1); $r | ForEach-Object { "  route: $_" }
      if ($r | Where-Object { $_ -match '^\d+ NOT AT SEA' }) { $next += $id }
    }
    $miss = $next
  }
}
function Missing($lines) { @($lines | Where-Object { $_ -match '^(\d+) NOT AT SEA' } | ForEach-Object { [int]([regex]::Match($_, '^(\d+)').Groups[1].Value) }) }
if ($GuestFirst) {   # S-sea-ai -GuestFirst (crash 0x0134E162 context): the guest alone at sea for 45 s, then the host
  # v5 (2026-11-30, after run 17: the guest's retries ran after the host's route, so the host would have been first): the
  # guest's retries come before the wait, and "guest at sea first" records whether the context was reached.
  $route = @(& (Join-Path $tools 'sea_route.ps1') $guestId 2>&1); $route | ForEach-Object { "  route: $_" }
  Retry-Route (Missing $route)
  $gm = [regex]::Match("$(& py -3.14 $pilotPy --pid $guestId status 2>&1)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  $gFirst = $gm.Success -and [double]$gm.Groups[1].Value -lt -4300 -and [double]$gm.Groups[1].Value -gt -4700 -and [double]$gm.Groups[2].Value -gt 2300 -and [double]$gm.Groups[2].Value -lt 2700
  "guest at sea first: $(if ($gFirst) { 'yes' } else { 'no' }) at $(Get-Date -Format HH:mm:ss)"
  "  guest first: host waits 45 s from $(Get-Date -Format HH:mm:ss)"; Start-Sleep 45
  try { [Microsoft.VisualBasic.Interaction]::AppActivate($hostId) } catch {}
  $r2 = @(& (Join-Path $tools 'sea_route.ps1') $hostId 2>&1); $r2 | ForEach-Object { "  route: $_" }
  Retry-Route (Missing $r2)
} else {
  $route = @(& (Join-Path $tools 'sea_route.ps1') $hostId $guestId 2>&1); $route | ForEach-Object { "  route: $_" }
  Retry-Route (Missing $route)
}
# v2 (2026-11-30, after runs 1-2: in each run one copy's BACK never opened the map, the host in run 1, the guest in run 2,
# retries too): a copy still not at sea goes into the water 30 m from the other copy's sea position (pilot teleport). It
# stands in the sea, not at its Jackdaw's helm: AI ship binding needs only the player at that spot.
function SeaPos($id) {
  $m = [regex]::Match("$(& py -3.14 $pilotPy --pid $id status 2>&1)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  if (-not $m.Success) { return $null }
  $x = [double]$m.Groups[1].Value; $y = [double]$m.Groups[2].Value
  if ($x -lt -4300 -and $x -gt -4700 -and $y -gt 2300 -and $y -lt 2700) { @($x, $y, [double]$m.Groups[3].Value) } else { $null }
}
$hs = SeaPos $hostId; $gs = SeaPos $guestId
if ($hs -and -not $gs) { "  guest to the water 30 m off the host: $(& py -3.14 $pilotPy --pid $guestId teleport ($hs[0] + 30) $hs[1] ($hs[2] + 1) 2>&1 | Select-Object -Last 1)"; Start-Sleep 5 }
# v3: never the host (run 3: a host in the water had no naval traffic, 0 ships tracked); V then fails (INVALID)
foreach ($r in @(@('host', $hostId), @('guest', $guestId))) {
  $m = [regex]::Match("$(& py -3.14 (Join-Path $tools 'pilot.py') --pid $r[1] status 2>&1)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
  $sea = $m.Success -and [double]$m.Groups[1].Value -lt -4300 -and [double]$m.Groups[1].Value -gt -4700 -and [double]$m.Groups[2].Value -gt 2300 -and [double]$m.Groups[2].Value -lt 2700
  "at sea $($r[0]): $(if ($sea) { 'yes' } else { 'no' }) pos=($($m.Groups[1].Value), $($m.Groups[2].Value), $($m.Groups[3].Value))"
}
"phase W at $(Get-Date -Format HH:mm:ss)"; Start-Sleep 60
"phase S at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Start-Sleep 240
"phase E at $(Get-Date -Format HH:mm:ss) guestLogLine $(LogLines $guestId) hostLogLine $(LogLines $hostId)"
Start-Sleep 3
"sea_ai_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "sea_ai_rig done"

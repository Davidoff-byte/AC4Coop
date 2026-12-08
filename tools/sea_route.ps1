# sea_route.ps1 - take running copies from the boot save to the Jackdaw's helm at sea, unattended.
#   .\tools\sea_route.ps1 <pid> [<pid> ...]
# Map fast travel to the sea point north of Havana (map (235,649)), the route of
# docs/evidence/fast-travel-and-havana-2026-11-22.md, replayed through the Pilot virtual pad ([Pilot] Enabled=1).
# Two boot places seen (2026-11-25): Havana city (x near 0) and Dry Tortuga (about (-4035, 4087)); the stick moves differ.
# Known miss (2026-11-25, 3/3): the Dry Tortuga moves end at the Havana docks (~(107,-77)); run the script again from there.
# Arrival: about (-4400..-4500, 2440..2560) at the helm, ~35 s after the confirm. If a copy reports NOT AT SEA, read
# %TEMP%\sea_route_<pid>.png (the map right before X).
# Closed loop (2026-11-30, after S-sea-ai run 17: the guest's open-loop moves ended at map (238,636), 13 units short, three
# times, X did nothing and A left the map open, so that copy stayed paused in the map for the whole run): the map cursor's
# "(x,y)" label is read by OCR (tools\map_cursor.ps1) to check the map opened (BACK retried up to 3 times), then stick
# pulses steer it onto (235,649) (the fast-travel point; up to 14 steps), and a copy whose map is still open after the
# confirm, or whose cursor never got there, has its map closed (B twice) so it is not left paused.
param([Parameter(Mandatory = $true, ValueFromRemainingArguments = $true)][int[]]$Pids)
$pilot = Join-Path $PSScriptRoot 'pilot.py'
. (Join-Path $PSScriptRoot 'map_cursor.ps1')
$target = @(235, 649)
function Close-Map([int]$p) { foreach ($k in 1, 2) { py -3.14 $pilot --pid $p tap B --sec 0.15 | Out-Null; Start-Sleep 1 } }
function Open-Map([int]$p) {
    for ($t = 1; $t -le 3; ++$t) {
        py -3.14 $pilot --pid $p tap BACK --sec 0.15 | Out-Null; Start-Sleep 3
        $xy = Get-MapCursor $p
        if ($xy) { "cursor $p map open (try $t) at ($($xy -join ','))"; return }
        "cursor $p map not open (try $t)"
        Close-Map $p
    }
}
function Steer-Cursor([int]$p) {   # sets $script:onTarget when the label reads the target; its log lines go to output
    $script:onTarget = $false; $script:assumed = $false; $k = 60.0; $prev = $null; $dur = 0; $floor = 0.03; $est = $null; $rej = 0; $last = $null
    for ($i = 0; $i -lt 14; ++$i) {
        $xy = Get-MapCursor $p
        $read = [bool]$xy
        if ($xy -and $last) {
            # S-sea-defaults run 11 ft1: the OCR read y 716 as 108 (a 7 taken for a 1) and the route steered away. A pulse of
            # <= 0.3 s moves the cursor < 100 map units, so a read over 250 from the last believed read is a misread: try the
            # OCR's known 1/7 confusion first, else drop it (a third such read in a row is believed). S-reserve run 1: an
            # estimate-based gate (60 units) dropped good reads, the target's included; the gate is on the last read now.
            $jd = [math]::Sqrt([math]::Pow($xy[0] - $last[0], 2) + [math]::Pow($xy[1] - $last[1], 2))
            if ($jd -gt 250) {
                foreach ($ax in 0, 1) { $sv = [string]$xy[$ax]; for ($c = 0; $c -lt $sv.Length; ++$c) {
                    $ch = $sv[$c]; if ($ch -ne '1' -and $ch -ne '7') { continue }
                    $alt = @($xy[0], $xy[1]); $alt[$ax] = [int]($sv.Substring(0, $c) + $(if ($ch -eq '1') { '7' } else { '1' }) + $sv.Substring($c + 1))
                    $ad = [math]::Sqrt([math]::Pow($alt[0] - $last[0], 2) + [math]::Pow($alt[1] - $last[1], 2))
                    if ($ad -le 250 -and $ad -lt $jd) { "cursor $p step $i read ($($xy -join ',')) taken as ($($alt -join ',')) (1/7 swap, $([math]::Round($ad)) from the last read)"; $xy = $alt; $jd = $ad }
                } }
            }
            if ($jd -gt 250 -and $rej -lt 2) { ++$rej; "cursor $p step $i read ($($xy -join ',')) is $([math]::Round($jd)) from the last read: taken as a misread"; $xy = $null; $read = $false } else { $rej = 0 }
        }
        if ($xy) { $last = $xy }
        if (-not $xy) {
            # S-sea-defaults run 3 (amendment 6): a map icon drawn over the label's last digits (frame sea_route_7404.png)
            # leaves the OCR empty while the cursor still moves; steer on, from where the last pulse should have put it
            if (-not $est) { "cursor $p step $i no label"; Start-Sleep 0.5; continue }
            $xy = @([int][math]::Round($est[0]), [int][math]::Round($est[1]))
            $ed = [math]::Sqrt([math]::Pow($target[0] - $xy[0], 2) + [math]::Pow($target[1] - $xy[1], 2))
            if ($ed -le 3) { "cursor $p step $i no label, estimated ($($xy -join ',')) within 3 of the target: taken as on it (the cursor snaps to the fast-travel point)"; $script:onTarget = $true; $script:assumed = $true; return }
            "cursor $p step $i no label, estimated ($($xy -join ','))"
        }
        $dx = $target[0] - $xy[0]; $dy = $target[1] - $xy[1]
        if ($dx -eq 0 -and $dy -eq 0) { "cursor $p on target after $i steps"; $script:onTarget = $true; return }
        if ($read -and $prev -and $dur -gt 0) {   # adapt the map units per second at stick magnitude 0.6 from the last pulse
            $moved = [math]::Sqrt([math]::Pow($xy[0] - $prev[0], 2) + [math]::Pow($xy[1] - $prev[1], 2))
            if ($moved -gt 0) { $k = [math]::Min(400, [math]::Max(10, 0.5 * $k + 0.5 * $moved / $dur)) }
            else { $floor = [math]::Min(0.3, 2 * $floor + 0.05) }   # S-sea-aboard run 2: 0.069 s pulses left it 4 units short
        }
        $d = [math]::Sqrt($dx * $dx + $dy * $dy)
        $dur = [math]::Round([math]::Min(0.3, [math]::Max($floor, $d / $k)), 3)
        $sx = [math]::Round(0.6 * $dx / $d, 3); $sy = [math]::Round(0.6 * $dy / $d, 3)
        "cursor $p step $i at ($($xy -join ',')) stick $sx $sy for $dur s (k $([math]::Round($k)))"
        py -3.14 $pilot --pid $p stick $sx $sy --sec $dur | Out-Null; Start-Sleep 0.7
        $step = [math]::Min($d, $k * $dur)
        $est = @(($xy[0] + $step * $dx / $d), ($xy[1] + $step * $dy / $d))
        $prev = if ($read) { $xy } else { $null }
    }
}
function Get-Frame([int]$p) {   # the pilot's frame counter (stalls while the game is paused in a menu or loading)
    $s = py -3.14 $pilot --pid $p status 2>&1 | Select-String 'frame=' | ForEach-Object { $_.Line }
    if ($s -match 'frame=(\d+)') { return [long]$Matches[1] }
    return -1
}
function Get-Pos([int]$p) {
    $s = py -3.14 $pilot --pid $p status 2>&1 | Select-String 'pos=' | ForEach-Object { $_.Line }
    if ($s -match 'pos=\((-?[\d.]+), (-?[\d.]+), (-?[\d.]+)\)') { return @([double]$Matches[1], [double]$Matches[2], [double]$Matches[3]) }
    return $null
}
foreach ($p in $Pids) {
    $pos = Get-Pos $p
    $dryTortuga = $pos -and [math]::Abs($pos[0] + 4035) -lt 300 -and [math]::Abs($pos[1] - 4087) -lt 300
    Open-Map $p                                                                     # map
    py -3.14 $pilot --pid $p tap RS --sec 0.15 | Out-Null; Start-Sleep 2            # world zoom
    if ($dryTortuga) {                                                              # cursor starts at map ~(249,789)
        py -3.14 $pilot --pid $p stick -0.1 -1 --sec 1.0 | Out-Null; Start-Sleep 0.5
        py -3.14 $pilot --pid $p stick 0.6 0.9 --sec 0.2 | Out-Null; Start-Sleep 0.5
        py -3.14 $pilot --pid $p stick 0.5 0.9 --sec 0.08 | Out-Null; Start-Sleep 0.5
        py -3.14 $pilot --pid $p stick 0.3 0.8 --sec 0.06 | Out-Null; Start-Sleep 1
    } else {                                                                        # Havana: cursor at map ~(240,607)
        py -3.14 $pilot --pid $p stick -0.15 1 --sec 0.27 | Out-Null; Start-Sleep 0.5
        py -3.14 $pilot --pid $p stick -0.05 1 --sec 0.1 | Out-Null; Start-Sleep 1
        $havanaEdge = $pos -and [math]::Abs($pos[0] - 104) -lt 30 -and [math]::Abs($pos[1] + 74) -lt 30
        if ($havanaEdge) {                                                          # (104..108,-74..-78): cursor lands at ~(238,640)
            py -3.14 $pilot --pid $p stick -0.4 0.9 --sec 0.12 | Out-Null; Start-Sleep 1
            py -3.14 $pilot --pid $p stick -0.3 0.9 --sec 0.08 | Out-Null; Start-Sleep 1   # 2026-11-25: needed to reach (235,649)
        }
    }
    Steer-Cursor $p
    py -3.14 $pilot --pid $p frame --out (Join-Path $env:TEMP "sea_route_$p.png") | Out-Null
    if (-not $script:onTarget) { "cursor $p never on ($($target -join ',')): map closed"; Close-Map $p; continue }
    py -3.14 $pilot --pid $p tap X --sec 0.15 | Out-Null; Start-Sleep 1.5           # "fast travel"
    py -3.14 $pilot --pid $p tap A --sec 0.15 | Out-Null; Start-Sleep 4             # confirm
    # the map's own exit hint, not the cursor label (an icon can hide the label; S-shipfire run 1 left an assumed target's
    # map open 56 s): still open 4 s after the confirm = no travel, closed at once
    if (Test-MapOpen $p) { "cursor $p map still open after the confirm: map closed"; Close-Map $p }
}
Start-Sleep 35
foreach ($p in $Pids) {
    $pos = Get-Pos $p
    $atSea = $pos -and $pos[0] -lt -4300 -and $pos[0] -gt -4700 -and $pos[1] -gt 2300 -and $pos[1] -lt 2700
    "$p $(if ($atSea) { 'AT SEA' } else { 'NOT AT SEA (read %TEMP%\sea_route_' + $p + '.png)' }) pos=$($pos -join ',')"
}

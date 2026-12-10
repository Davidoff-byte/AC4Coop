# Builds THE co-op package: <Out>\AC4Coop-<commit>\ (+ .zip). One package for players: the launcher plus the same files
# for a manual install. Run after the v2 Release build, v2\eosbridge\build.cmd and the launcher build.
#   AC4CoopLauncher.exe, README.txt
#   files\AC4Coop.asi (bin\v2\Release)  dinput8.dll (Ultimate ASI Loader)  known_builds.txt  AC4Coop.ini (v2 template)
#         collect.ps1 (the launcher's Save logs)
#   files\eos\      eos_bridge.exe (/MT, no VC runtime) + EOSSDK-Win64-Shipping.dll + XAudio2_9Redist.dll + eos.ini
#   files\coop_ui\  Lato fonts + licence (the launcher's own UI font)
# eos.ini holds the EOS client credentials: it comes from the ignored local\eos.ini, goes into the package only, and is
# never printed. The package and zip are build output: never commit them.
# -Loader: Ultimate ASI Loader (Win32 dinput8.dll), default the ignored local\dinput8.dll.
# -Overrides <file>: key=value lines applied to the packaged AC4Coop.ini (replace in place, else add); a [Section] line
#   switches the target section (default [Coop]). e.g. tools\two_machine\e4.overrides.
# -Guide <file>: copied into the package as GUIDE.md. -Tag <name>: appended to the package name (e.g. test-2026-11-25).
param(
    [string]$Out = (Join-Path $PSScriptRoot "..\..\..\dist"),
    [string]$Loader = (Join-Path $PSScriptRoot "..\local\dinput8.dll"),
    [string]$Overrides = "",
    [string]$Guide = "",
    [string]$Tag = ""
)
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..")
$commit = (git -C $root rev-parse --short HEAD).Trim()
$dirty = (git -C $root status --porcelain --untracked-files=no) -ne $null
$name = "AC4Coop-$commit" + $(if ($dirty) { "-dirty" } else { "" }) + $(if ($Tag) { "-$Tag" } else { "" })
$pkg = Join-Path $Out $name
$need = @{
    "bin\AC4CoopLauncher.exe" = "AC4CoopLauncher.exe"; "bin\v2\Release\AC4Coop.asi" = "files\AC4Coop.asi";
    "known_builds.txt" = "files\known_builds.txt"; "v2\AC4Coop.ini" = "files\AC4Coop.ini";
    "local\eos.ini" = "files\eos\eos.ini"; "tools\two_machine\collect.ps1" = "files\collect.ps1"
}
foreach ($f in "eos_bridge.exe", "EOSSDK-Win64-Shipping.dll", "XAudio2_9Redist.dll") { $need["bin\v2\eos\$f"] = "files\eos\$f" }
foreach ($f in "LatoLatin-Regular.ttf", "LatoLatin-Bold.ttf", "OFL-Lato.txt") { $need["coop_ui\$f"] = "files\coop_ui\$f" }
foreach ($k in $need.Keys) { if (-not (Test-Path (Join-Path $root $k))) { throw "missing $k" } }
if (-not (Test-Path $Loader)) { throw "missing loader $Loader (Ultimate ASI Loader, Win32)" }
$prod = (Get-Item -LiteralPath $Loader).VersionInfo.ProductName
if ($prod -notmatch "ASI.Loader") { throw "$Loader is not Ultimate ASI Loader (ProductName '$prod')" }

if (Test-Path $pkg) { Remove-Item -Recurse -Force $pkg }
New-Item -ItemType Directory -Force (Join-Path $pkg "files\eos"), (Join-Path $pkg "files\coop_ui") | Out-Null
foreach ($k in $need.Keys) { Copy-Item -LiteralPath (Join-Path $root $k) -Destination (Join-Path $pkg $need[$k]) }
Copy-Item -LiteralPath $Loader -Destination (Join-Path $pkg "files\dinput8.dll")
if ($Overrides) {
    $iniPath = Join-Path $pkg "files\AC4Coop.ini"
    $ini = [IO.File]::ReadAllText($iniPath)
    $sec = "Coop"; $ovOut = New-Object System.Collections.Generic.List[string]; $ovSec = ""
    foreach ($line in Get-Content $Overrides) {
        if ($line -match '^\s*\[(\w+)\]\s*$') { $sec = $Matches[1]; continue }
        if ($line -match '^\s*#' -or $line -notmatch '^\s*(\w+)\s*=\s*(.*)$') { continue }
        $k = $Matches[1]; $v = $Matches[2].Trim()
        $m = [regex]::Match($ini, "(?ms)^\[$sec\][^\r\n]*\r?\n.*?(?=^\[|\z)")
        if (-not $m.Success) { throw "no [$sec] section in the ini" }
        $body = $m.Value
        if ($body -match "(?m)^$k\s*=") { $body = [regex]::Replace($body, "(?m)^$k\s*=.*$", "$k=$v") }
        else { $body = [regex]::Replace($body, "^(\[$sec\][^\r\n]*\r?\n)", "`$1$k=$v`r`n") }
        $ini = $ini.Substring(0, $m.Index) + $body + $ini.Substring($m.Index + $m.Length)
        "override [$sec] $k=$v"
        if ($sec -ne $ovSec) { $ovOut.Add("[$sec]"); $ovSec = $sec }
        $ovOut.Add("$k=$v")
    }
    [IO.File]::WriteAllText($iniPath, $ini)
    # The launcher writes these into an existing player ini at every start (launcher/main.cpp ApplyPackageOverrides).
    $ovOut | Set-Content -Encoding ascii (Join-Path $pkg "files\overrides.ini")
}
if ($Guide) { Copy-Item -LiteralPath $Guide -Destination (Join-Path $pkg "GUIDE.md") }
$hash = (Get-FileHash (Join-Path $pkg "files\AC4Coop.asi") -Algorithm SHA256).Hash.ToLower()
@"
AC4 Co-op ($name) - Assassin's Creed IV Black Flag, PC 1.08 only
(AC4BFSP.exe 45,056,040 bytes, sha256 bc11ad7924e1eca7...). 2 players (3-4 with [Coop] Players).
Both players use this same package.

PLAY (launcher)
  1. Unzip this folder anywhere (keep the files\ folder next to AC4CoopLauncher.exe).
  2. Run AC4CoopLauncher.exe and check it found your game. It installs the mod into the game folder.
  3. Host: the Host tab - a server name, Listed (in the browser) or private (code only), HOST AND PLAY.
     Join: the Browse tab - pick a game, JOIN; or the Join by code tab - the host's 6-character code.
  The connection goes through Epic Online Services (P2P, Epic's relay when a direct path fails):
  no port forwarding, no VPN, no Epic account.
  Starting the game from Steam or Ubisoft Connect runs the normal game without co-op.

MANUAL INSTALL (no launcher)
  1. Copy everything inside files\ except coop_ui\ and collect.ps1 (AC4Coop.asi, dinput8.dll, known_builds.txt,
     AC4Coop.ini and the eos folder) into the game folder, next to AC4BFSP.exe.
  2. Set [Net] in AC4Coop.ini, then start AC4BFSP.exe directly.
     Host:  Mode=host. ServerName= is the name in the browser; Public=0 hides it (code only). The 6-character code is
            in the window title and the log (phase1_log_<pid>.txt); F7 copies it.
     Guest: Mode=join and JoinCode=<the host's code>, or copy the code and press F8 in the game.
     Same PC (two copies): Mode=manual on both; the second copy joins the first by itself.
     Transport=udp: the older direct link (IP-based code, UPnP, LocalPort 47801/UDP) for LAN or VPN setups.
  The mod refuses any other game build (it logs UNKNOWN_BUILD and patches nothing).

ON BY DEFAULT
  The partner's body (with its worn weapons, and an idle pose while its game is paused); guards by ownership (combat,
  kills, stealth, your assassination on the partner's screen with the same death, hit blood and sound, smoke bombs,
  hired groups, the partner's aiming); the host's AI
  ships on the guest; the partner's Jackdaw with its look, water, sails and broadsides, and standing on it while it
  sails; naval combat and boarding; PvP between the two Jackdaws; weather and time of day from the host; one wanted
  level; plunder, chests, shanties and animus fragments for both; fort tower hits and captures on both; the guest plays
  on the host's save (join at the title screen); the partner on the HUD, minimap and map; F6 goes to the partner;
  F9 fast travel together; crash guards.
  Built but off ([Coop] in AC4Coop.ini, set to 1 to try; each one's state is written next to it): Players=3 or 4,
  PeerShipDeck, PuppetBlendLerp, ReplicaDie=2, FighterType, PuppetNav, GhostFaction.

KNOWN LIMITS
  Story missions are NOT shared. Each game runs its own copy of the mission: when the host starts one, the guest is not
  in it (no mission targets, cutscenes or objectives on the guest's screen) and the guest's story does not advance. The
  guest loads the host's last save when it joins at the title screen (tested on one PC only), so after the host's game
  has saved past a mission, the guest can restart and rejoin to catch up. Play it as open-world
  co-op (sailing, naval combat, boarding, forts, guards, plunder) with the host doing the story. Viewpoints and the map
  reveal are not shared either.
  GUEST, BACK UP YOUR SAVE FIRST: while joined, the guest's game writes the host's save into the guest's save slot, so
  the guest's own progress in that slot is replaced. The mod keeps a copy of the guest's own save the first time, in
  AC4Coop_save_backup\ in the game folder (the OLDEST key<N>_... file of a slot is the guest's own; later ones hold the
  host's). Copy your save folder somewhere safe before your first join as a guest.
  Tested on one PC with two game copies. Over two PCs (one session so far) the link and ship sync held; combat with
  enemies was rough and a boarding crashed the guest: CoordGate=1 (on in this package) guards that crash, untested
  over two PCs yet. Keep both games in front while playing if you can: a minimized game used to skew the clock (fixed
  in this version, EosTimerOptOut=1). Report crashes with the launcher's Save logs.

LOGS
  phase1_log_<pid>.txt in the game folder, eos\bridge_<pid>.log. To send them: the launcher's Advanced section,
  Save logs (a zip on your Desktop). The logs hold your PC's IP address: send the zip only to the mod's author.

AC4Coop.asi sha256 $hash
"@ | Set-Content -Encoding ascii (Join-Path $pkg "README.txt")
$zip = "$pkg.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $pkg "*") -DestinationPath $zip
"package $pkg"
"zip     $zip ($([math]::Round((Get-Item $zip).Length / 1MB, 1)) MB)"
"asi     sha256 $hash"
"loader  $prod $((Get-Item -LiteralPath $Loader).VersionInfo.FileVersion)"

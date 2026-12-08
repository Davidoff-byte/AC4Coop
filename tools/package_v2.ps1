# Builds the v2 install package: <Out>\AC4Coop-v2-<commit>\ (+ .zip). Run after the v2 Release build.
#   AC4Coop.asi (bin\v2\Release), dinput8.dll (Ultimate ASI Loader), known_builds.txt, AC4Coop.ini (the v2 template),
#   README.txt (install, host / join, the keys that are off by default).
# The package and zip are build output: never commit them.
#   tools\package_v2.ps1 [-Out <dir>] [-Loader <dinput8.dll>] [-Tag <name>]
param(
    [string]$Out = (Join-Path $PSScriptRoot "..\..\..\dist"),
    [string]$Loader = (Join-Path $PSScriptRoot "..\..\..\dist\AC4Coop-Launcher-8afd481\files\dinput8.dll"),
    [string]$Tag = ""
)
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..")
$commit = (git -C $root rev-parse --short HEAD).Trim()
$dirty = (git -C $root status --porcelain --untracked-files=no) -ne $null
$name = "AC4Coop-v2-$commit" + $(if ($dirty) { "-dirty" } else { "" }) + $(if ($Tag) { "-$Tag" } else { "" })
$pkg = Join-Path $Out $name
$asi = Join-Path $root "bin\v2\Release\AC4Coop.asi"
foreach ($f in $asi, (Join-Path $root "known_builds.txt"), (Join-Path $root "v2\AC4Coop.ini"), $Loader) { if (-not (Test-Path $f)) { throw "missing $f" } }
$prod = (Get-Item -LiteralPath $Loader).VersionInfo.ProductName
if ($prod -notmatch "ASI.Loader") { throw "$Loader is not Ultimate ASI Loader (ProductName '$prod')" }
if (Test-Path $pkg) { Remove-Item -Recurse -Force $pkg }
New-Item -ItemType Directory -Force $pkg | Out-Null
Copy-Item -LiteralPath $asi -Destination (Join-Path $pkg "AC4Coop.asi")
Copy-Item -LiteralPath $Loader -Destination (Join-Path $pkg "dinput8.dll")
Copy-Item -LiteralPath (Join-Path $root "known_builds.txt") -Destination (Join-Path $pkg "known_builds.txt")
Copy-Item -LiteralPath (Join-Path $root "v2\AC4Coop.ini") -Destination (Join-Path $pkg "AC4Coop.ini")
# eos\: the EOS bridge ([Net] Transport=eos, docs/v2/design/eos-core.md). eos.ini holds the client credentials: from the
# ignored local\eos.ini into the package only, never printed or committed.
New-Item -ItemType Directory -Force (Join-Path $pkg "eos") | Out-Null
foreach ($f in "bin\v2\eos\eos_bridge.exe", "bin\v2\eos\EOSSDK-Win64-Shipping.dll", "bin\v2\eos\XAudio2_9Redist.dll", "local\eos.ini") {
    $src = Join-Path $root $f; if (-not (Test-Path $src)) { throw "missing $f" }
    Copy-Item -LiteralPath $src -Destination (Join-Path $pkg "eos")
}
$hash = (Get-FileHash -Algorithm SHA256 $asi).Hash.ToLower()
@"
AC4Coop v2 ($commit) - co-op for Assassin's Creed IV Black Flag (PC 1.05 only): 2 players, 3-4 with [Coop] Players

Install (both PCs, the same package):
  1. Copy AC4Coop.asi, dinput8.dll, known_builds.txt, AC4Coop.ini and the eos folder into the game folder (next to
     AC4BFSP.exe). The launcher package (AC4CoopLauncher.exe) does this for you and adds a server browser.
  2. Start AC4BFSP.exe directly (not through Steam's overlay launcher if it gives trouble).
  The mod refuses any other game build than 1.05 (it logs UNKNOWN_BUILD and patches nothing).

Connect ([Net] in AC4Coop.ini; Transport=eos: Epic Online Services P2P with Epic's relay as fallback - no port
forwarding, no VPN, no Epic account):
  Host:  Mode=host. ServerName= is the name in the browser; Public=0 hides it (code only). The 6-character code is in
         the window title and the log (phase1_log_<pid>.txt); F7 copies it.
  Guest: Mode=join and JoinCode=<the host's code> (or EosLobby=<the lobby id from the browser>), or copy the code and
         press F8 in the game.
  Same PC (two copies): Mode=manual on both; the second copy joins the first by itself.
  Transport=udp: the older direct link (IP-based lobby code, UPnP, LocalPort 47801/UDP) for LAN or VPN setups.

On by default: the partner's body (with its worn weapons, and an idle pose while its game is paused); guards by
  ownership (combat, kills, stealth, your assassination on the partner's screen with the same death, hit blood and sound);
  the host's AI ships on the guest; the partner's Jackdaw (PeerShip) with its look, its water and sails, its broadsides,
  and standing on it while it sails (WalkPartnerShip); naval combat and boarding (Naval, Boarding); PvP between the two
  Jackdaws (PvpShips); weather and time of day from the host; one wanted level (SharedNotoriety); plunder, chests,
  shanties and animus fragments for both (SharedRewards, SharedCollect); fort tower hits and captures on both; the guest
  plays on the host's save (SaveFollow: join at the title within SaveFollowWaitSec); the partner on the HUD, minimap and
  map (PartnerMarker); F6 goes to the partner (on foot: beside them; at your wheel: your Jackdaw beside theirs); F9 fast
  travel together (TravelFollow); the guest's clock follows the host's (JoinerClock); crash guards.
Built but off ([Coop], set to 1 to try; each one's state is written next to it in the ini and in docs/v2/STATUS.md):
  Passed their own tests: Players=3 or 4 (the host relays between guests), PeerShipDeck (the partner's body on its deck;
  slips far from you).
  Built, not yet passed: PuppetOverlay (the partner's aim), PuppetBlendLerp, ReplicaDie=2, FighterType, PuppetNav,
  SmokeSync, HiredSync, GhostFaction.
[Boot] AutoContinue=0: choose the save at the menu (1 boots straight into the last save).

AC4Coop.asi sha256 $hash
"@ | Set-Content -Encoding ascii (Join-Path $pkg "README.txt")
$zip = "$pkg.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $pkg "*") -DestinationPath $zip
"package $pkg"
"zip $zip ($([math]::Round((Get-Item $zip).Length / 1KB)) KB)"
"asi sha256 $hash"

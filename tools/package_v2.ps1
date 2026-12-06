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
$hash = (Get-FileHash -Algorithm SHA256 $asi).Hash.ToLower()
@"
AC4Coop v2 ($commit) - co-op for Assassin's Creed IV Black Flag (PC 1.05 only): 2 players, 3-4 with [Coop] Players

Install (both PCs, the same package):
  1. Copy AC4Coop.asi, dinput8.dll, known_builds.txt and AC4Coop.ini into the game folder (next to AC4BFSP.exe).
  2. Start AC4BFSP.exe directly (not through Steam's overlay launcher if it gives trouble).
  The mod refuses any other game build than 1.05 (it logs UNKNOWN_BUILD and patches nothing).

Connect ([Net] in AC4Coop.ini):
  Host:  Mode=host. The host's log (phase1_log_<pid>.txt) prints a lobby code XXXX-XXXX-XXXX (also in the window title
         and on the clipboard; F7 copies it again). Upnp=1 opens the port on the router when it allows UPnP.
  Guest: Mode=join and JoinCode=<the host's code>, or copy the code and press F8 in the game.
  Same PC (two copies): Mode=manual.

On by default: the partner's body; guards by ownership (combat, kills, stealth); the host's AI ships on the guest; the
  partner's Jackdaw (PeerShip) with naval combat and boarding (Naval, Boarding); weather and time of day from the host
  (WorldWeather, WorldTime); AI ships ignore the partner's Jackdaw copy (GhostNeutral); the partner's Jackdaw
  customization (PeerShipLook); the AI ships' full hull on both (NavalMaxMirror); fort tower hits on both (Forts) and a
  captured fort's towers spare both (FortCapture); crash guards (NavNullGuard, PropCacheGuard, DeadListenerGuard).
Built but off ([Coop], set to 1 to try; each one's state is written next to it in the ini and in docs/v2/STATUS.md):
  Passed their own tests: Players=3 or 4 (the host relays between guests), AssassinPair (your assassination on the
  partner's screen), SharedNotoriety (one wanted level), SharedRewards (plunder for both), TravelFollow / TravelKey (fast
  travel together), WalkPartnerShip (stand on the partner's ship while it sails), PeerShipFire (the partner's
  broadsides on your screen), PvpShips, PartnerMarker (the partner on the HUD, minimap and map), PeerShipDeck /
  PeerShipWater / PeerShipSails (10 min; the body slips far from the partner), HitFx (hit blood on the partner's
  screen; no hit sound yet), PuppetGear=2 (the partner's worn weapons).
  Built, not yet passed: PuppetOverlay (the partner's aim; fixes the stuck aim), PuppetBlendLerp, ReplicaDie=2,
  FighterType, SmokeSync, HiredSync, ActionNullGuard (a crash guard).
  RegroupKey=117 (F6): on foot, go to the partner's side; at your wheel, your Jackdaw goes beside the partner's ship.

AC4Coop.asi sha256 $hash
"@ | Set-Content -Encoding ascii (Join-Path $pkg "README.txt")
$zip = "$pkg.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $pkg "*") -DestinationPath $zip
"package $pkg"
"zip $zip ($([math]::Round((Get-Item $zip).Length / 1KB)) KB)"
"asi sha256 $hash"

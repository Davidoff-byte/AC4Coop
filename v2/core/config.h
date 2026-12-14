#pragma once
// v2 typed config (ARCHITECTURE.md s4, R5). Read once at init from AC4Coop.ini next to the ASI (Paths::Ini), printed in
// full, never re-read. Defaults are the verified values; each key carries its evidence in config.cpp.
#include <cstdint>

namespace v2 {

struct Config {
    // [Display] (boot, before the engine creates its window)
    int  fullscreen;          // Fullscreen
    int  borderless;          // Borderless
    // [Launcher]
    int  requireArm;          // RequireArm: inert unless started by the co-op launcher (AC4Coop.armed < ArmWindowSec old)
    int  armWindowSec;        // ArmWindowSec
    // [Boot]
    int  multiInstance;       // MultiInstance: unique mutex per process (two copies on one PC)
    int  skipIntro;           // SkipIntroVideos
    int  autoContinue;        // AutoContinue: title "press start" + continue the save
    int  autoContinueSlot;    // AutoContinueSlot (-1 = most recent)
    int  noPause;             // NoPause: keep simulating when the window loses focus
    // [Net]
    char netMode[16];         // Mode: manual | host | join
    char peerIp[64];          // PeerIP
    int  peerPort;            // PeerPort
    int  localPort;           // LocalPort
    char bindIp[64];          // BindIP
    char joinCode[32];        // JoinCode
    int  upnp;                // Upnp: Mode=host maps LocalPort on the router (UPnP-IGD)
    char stunServer[128];     // StunServer: Mode=host asks it through the game socket; empty = none
    int  joinerClock;         // JoinerClock: a joiner's host time before its first sync and across rejoins
    int  clockLowRtt;         // ClockLowRtt: PeerClock's level over the lowest-rtt quarter of the window (net/peerclock.h)
    int  vpnCode;             // VpnCode: share a VPN adapter's code when no internet code is good
    char netTransport[8];     // Transport: udp | eos (docs/v2/design/eos-core.md)
    char serverName[40];      // ServerName: the name in the EOS server browser
    int  netPublic;           // Public: 1 = listed in the browser, 0 = join by code only
    char eosLobby[72];        // EosLobby: Mode=join, the lobby id picked in the browser
    char eosRelay[8];         // EosRelay: allow | force (test) | none
    int  eosRedundant;        // EosRedundant: 0 off, 1 relayed links, 2 every link (eos-core.md K3/K4)
    int  eosJamGuard;         // EosJamGuard: 1 = the bridge's relay-jam guards (eos-core.md K5)
    int  eosTimerOptOut;      // EosTimerOptOut: 1 = the bridge's --timer-optout (timer-2026-12-10.md)
    int  eosBridgePort;       // EosBridgePort: a joiner's loopback port to its bridge (+ the copy's slot - 1)
    int  clockSkewSec;        // ClockSkewSec (DevTools): seconds added to this copy's clock
    // [Coop]
    int  players;             // Players
    int  avatar, guards, combat, aiShips, peerShip, naval, boarding, worldTime, forts;
    int  sinkDrops;           // SinkDrops: a sinking ship's supply / survivor drop happens on every copy or none
    int  fortTowers;          // FortTowers: towers down on the host are killed on the guest (kind-4 event)
    int  fortCapture;         // FortCapture: a fort captured on one copy (its towers spare the player) is captured on the other
    int  fighterTypeFallback; // FighterTypeFallback: with FighterType, a guard of no matching type gets a body of another type
    int  fighterType;         // FighterType: guard pairing / replica builds keep the owner's fight archetype (bug 4)
    int  puppetPauseIdle;     // PuppetPauseIdle: a silent partner (map, menu, pause) stands in its last idle pose
    int  puppetBlendLerp;     // PuppetBlendLerp: the puppet's blend factors interpolated between the two anims around T
    int  puppetOverlay;       // PuppetOverlay: the peer's layer-1 overlay on its puppet, stopped when idle (bugs 2 and 7)
    int  puppetNav;           // PuppetNav: start the guest's body's CSrvNavigation (v1 PuppetNavService)
    int  puppetSkinDiag;      // PuppetSkinDiag: 10 Hz [Skin] lines: the puppet skeleton pose root vs its entity (read-only)
    int  puppetRetarget;      // PuppetRetarget: frames between re-issues of the peer action the puppet did not take (0 off)
    int  coopClasses;         // CoopClasses: co-op bodies are engine classes of their own (engine/coopclass.h)
    int  navReplica;          // NavReplica: on the ground the partner's body walks itself via engine/movesdk (phase 4 PoC)
    int  puppetGear;          // PuppetGear: the local player's worn weapons cloned onto the puppet's bones (bug 7 remainder)
    int  ownCombat;           // OwnCombat: Guards=2 hands a guard to the player fighting it and seeds the fight there (R-own-4/5)
    int  ownConflict;         // OwnConflict: with OwnCombat, the seed's stimuli wait for the released guard's AI and its own reaction starts the fight
    int  replicaAliasKeep;    // ReplicaAliasKeep: a replica guard body that drops the streamed action for 2 updates plays it again
    int  replicaHold;         // ReplicaHold: a replica guard body the scan reads > 0.75 m off its plan gets a physics write
    int  ownRebody;           // OwnRebody: our own NetId another machine owns gets a body here like theirs (pairing, replica spawn)
    int  ownJoinResync;       // OwnJoinResync: on our guard session start, kOwnHello to every peer; on one, our join resync to it
    int  replicaBlind;        // ReplicaBlind: a replica guard's sight answers "no player" (R-own-2: one simulator)
    int  ownNear;             // OwnNear: a guard goes to the nearer player's machine (R-own-3b), so detection runs natively there
    int  assassinPair;        // AssassinPair: our player's assassination of a synced guard plays the victim's paired half on every copy (3E)
    int  assassinPairExact;   // AssassinPairExact: the killer's puppet uses the killer copy's a/b/type, so both copies play one variant
    int  pauseBeat;           // PauseBeat: a copy whose world is paused tells its peers from the net thread (sync/pausebeat)
    int  playerStatus;        // PlayerStatus: our player's life / dead / loading to every peer (sync/status)
    int  missionObserve;      // MissionObserve: our story mission + objective to every peer, logged and compared (sync/mission)
    int  saveFollow;          // SaveFollow: the guest loads and writes the host's game save (sync/savefollow)
    int  saveFollowWaitSec;   // SaveFollowWaitSec: a guest's first slot read waits this long for the host's save
    int  hitFx;               // HitFx: native melee hit FX and hit sounds replayed on the other copies' bodies (3E, sync/hitfx)
    int  replicaSpawn;        // ReplicaSpawn: owned guards (Guards=2) build a replica body for a remote guard with none here (engine/spawnlib)
    int  guardKeyBind;        // GuardKeyBind: guards carry their spawn key and the guest binds keyed copies by key (engine/spawnkey)
    int  guestShipTraffic;    // GuestShipTraffic: 0 = the guest declines its own naval spawns in the shared area
    int  shipReplay;          // ShipReplay: the guest builds missing host ships (engine/spawnlib ship path)
    int  buildLock;           // BuildLock: our puppet build excludes the engine's EntityBuilder applies (engine/buildlock)
    int  shipReserveWorld;    // ShipReserveWorld: the Jackdaw reserve spec lives while its naval manager is the current World's (engine/spawnlib)
    int  shipReplaySettleMs;  // ShipReplaySettleMs: after a world reload, engine/spawnlib fires no ship build for this long (old wants dropped)
    int  peerShipDeck;        // PeerShipDeck: with PeerShip, the partner's body is drawn on its ghost's deck (deck pose x ghost pose)
    int  peerShipWater;       // PeerShipWater: with PeerShip, the ghost's height and tilt come from the local water (+ its draft)
    int  worldWeather;        // WorldWeather: the guest's weather follows the host's (sync/weather)
    int  sharedNotoriety;     // SharedNotoriety: one land and one naval wanted level for the pair (sync/notoriety)
    int  declineShipsOnly;    // DeclineShipsOnly: the guest's CrowdHerder decline refuses ship specs only
    int  shipSails;           // ShipSails: the host's AI ships' sail state on their bound hulls (and the ghost) through the nav apply detour
    int  shipLook;            // ShipLook: the host's AI ship template + row selection relayed; the guest replays / binds by it (sync/ships)
    int  shipDamage;          // ShipDamage: the host's per-element damage stages (WatercraftDestruction) on the guest's bound hulls
    int  shipCripple;         // ShipCripple: the host's cripple posts the engine's cripple event on the guest's bound hull
    int  shipReentry;         // ShipReentry: a ship that leaves the radius keeps its NetId; the guest parks its hull and rebinds it
    int  shipReentryParkSec;  // ShipReentryParkSec: how long the guest keeps a parked hull for its NetId
    int  peerShipSails;       // PeerShipSails: with PeerShip, the partner's SailState goes to its ghost through the engine setter
    int  peerShipRangeM;      // PeerShipRangeM: the ghost is kept within this distance of our ship, built within 150 m less
    int  peerShipReAdd;       // PeerShipReAdd: a held ghost out of the world is added to it again
    int  peerShipHold;        // PeerShipHold: one strong handle ref of ours on the ghost while we keep it
    int  peerShipKeepFar;     // PeerShipKeepFar: the engine's request unspawn (sub_79B920 mode 4) is refused for the ghost
    int  navalMaxMirror;      // NavalMaxMirror: the guest's bound AI hulls take the host's max hull (engine/pvp SetMaxHullEngine)
    int  propCacheGuard;      // PropCacheGuard: crash 0x00539D6E guard (engine/naval)
    int  ownedSpecRedirect;   // OwnedSpecRedirect: crash 0x00F8F34A guard (engine/spawnlib)
    int  clientLookupGuard;   // ClientLookupGuard: crash 0x005BC9F8 guard (engine/spawnkey)
    int  navNullGuard;        // NavNullGuard: crash 0x01A64ADA guard (engine/naval)
    int  deadListenerGuard;   // DeadListenerGuard: crash 0x00519E66 guard (engine/fight)
    int  sightOwnerRecheck;   // SightOwnerRecheck: crash 0x006F5F7E guard (engine/sense, 0x010390CB)
    int  actionNullGuard;     // ActionNullGuard: crash 0x00681AED guard (engine/actguard)
    int  hiredSync;           // HiredSync: dancers / brutes that left their group spot are owned by that copy (pinned)
    int  coordGate;           // CoordGate: our guard death / take steps wait for AI coordinator updates (crash 0x009FF6B0)
    int  logAiFire;           // [Log] AiFire: count the three group-volley implementations per ship (read-only probe)
    int  logCivCensus;        // [Log] CivCensus: 5 Hz [CivC] lines of the civilian / animal lane (S-civ judge)
    int  logDeck;             // [Log] Deck: once a second the ship-local pose of every guard body standing on a ship (parity K1/K2)
    int  crewDeck;            // CrewDeck: replica bodies on a ship streamed and placed in that ship's frame (sync/deck)
    int  statechartGuard;     // StatechartGuard: skip a statechart transition whose state descriptors are not valid (R6 0x009F9444)
    int  removeOnce;          // RemoveOnce: watch world removals (0x005A8AC0) of ships we built; never remove one twice
    int  spawnGapMs;          // SpawnGapMs: least time between two replica guard spawns (engine/spawnlib)
    int  replicaDie;        // ReplicaDie: a killed replica enters the engine's Dead context (bug 1, engine/npc Die)
    int  smokeSync;           // SmokeSync: our smoke bombs spawned on the other copies (sync/smoke)
    int  partnerMarker;       // PartnerMarker: the partner on the minimap and world map (sync/marker)
    int  peerShipFire;        // PeerShipFire: the partner's broadsides are fired by its ghost here, for the look (sync/shipfire)
    int  ghostNeutral;        // GhostNeutral: EnemyOf answers no for any pair with a partner's ghost (engine/faction)
    int  ghostFaction;        // GhostFaction: a partner's ghost takes our ship's faction (sync/ghostfaction)
    int  puppetLook;          // PuppetLook: the partner's body built with its own builder id / selector keys (sync/puppetlook)
    int  travelSpreadStepCm;  // TravelSpreadStepCm: with TravelSpread, the 80 m move as at most this many cm a frame (0 = one jump)
    int  travelSpread;        // TravelSpread: after a travel the guest moves its Jackdaw 80 m off the partner's if within 45 m (sync/regroup)
    int  regroupKey;          // RegroupKey: a virtual-key code; pressed on foot, you go to the partner's side (sync/regroup)
    int  travelFollow;        // TravelFollow: 1 = our fast travels go to the partner, its other world is noticed, keys take you there; 2 = + follow at once (sync/travel)
    int  travelKey;           // TravelKey: a virtual-key code; pressed, you fast-travel to the partner's last destination (sync/travel)
    int  walkPartnerShip;     // WalkPartnerShip: standing on the partner's ghost while it sails (sync/walkship)
    int  shipRemoveByRequest; // ShipRemoveByRequest: remove the ships we built through their spawning request (crash 0x00539D6E)
    int  peerShipLook;        // PeerShipLook: the partner's ghost Jackdaw wears the partner's customization (sync/shiplook)
    int  pvpShips;            // PvpShips: the players' Jackdaws can damage each other (engine/pvp; the owner applies)
    int  sharedRewards;       // SharedRewards: the engine's own sink drops / capture plunder for both players who hit the ship (sync/rewards)
    int  sharedRewardsWindowSec;   // SharedRewardsWindowSec: "hit the ship" = our own hit within this many s
    int  collectCoordEntity;  // CollectCoordEntity: supply drop / domino identity by their entity via the coordinator chain (engine/collect)
    int  writeGuard;          // WriteGuard: refuse a non-finite transform write (core/finite; always logged)
    int  crewDeckDrawn;       // CrewDeckDrawn: CrewDeck uses only a partner ghost that is in the world, and the ship the engine says a body stands on (sync/deck)
    int  civilianRelay;       // CivilianRelay: host-owned civilians near the guest, driven there (sync/owned, civ_policy.h)
    int  civRadiusM;          // CivRadiusM: the shared area for civilians (m around a remote player / the host's player)
    int  civMax;              // CivMax: most civilian NetIds the host keeps at once
    int  animalRelay;         // AnimalRelay: host-owned animals near the guest, driven there (sync/owned, civ_policy.h)
    int  civLoadRadiusM;      // CivLoadRadiusM: the crowd's outer load radius (engine/crowdload.h), 0 = vanilla
    int  civLoadKeepM;        // CivLoadKeepM: the crowd's inner keep radius, 0 = vanilla
    int  civKeepPaired;       // CivKeepPaired: the guest's crowd never despawns a body we paired (engine/crowdkeep.h)
    int  civHideSurplus;      // CivHideSurplus: the guest hides its own unpaired civilians inside the shared area
    int  crewKeep;            // CrewKeep: a player's Jackdaw crew never changes owner; bodies we built are never adopted (sync/owned)
    int  replicaDieOwnAction; // ReplicaDieOwnAction: with ReplicaDie=2, the alias playing at the owner's death report is its death action (sync/owned)
    int  replicaDieHold;      // ReplicaDieHold: with ReplicaDie=2, engine action requests on a dead replica are refused (engine/npc DeadHold)
    int  replicaDieContext;   // ReplicaDieContext: with ReplicaDie=2, a dead replica is switched to the engine's Dead context, state 2 (engine/npc DeadContext)
    int  sharedCollect;       // SharedCollect: a chest / collectible taken on one copy is taken on the partner's too, reward on both (sync/collect)
    int  puppetDelayMs, guardDelayMs, aiShipDelayMs, peerShipDelayMs;
    int  syncRadiusM, shipSyncRadiusM;
    // [Log]
    int  logLevel;            // Level: 0 debug, 1 info, 2 warn, 3 error
    int  logDetect;           // Detect: log every guard detection start (observe-only hook at 0x0131EFD5)
    int  logCrowd;            // Crowd: every NPC human near our player (hired dancers / brutes census)
    int  logHire;             // Hire: the hired-group logic (GcLGroupManipulation) and dancer / brute body diffs
    int  logCtl;              // Ctl: every action controller of our player and the puppets on change (bugs 2 and 7)
    int  logPauseProbe;       // PauseProbe: '[Pause]' lines, the World pause counter (+0x8BC) on change, net thread
    int  devFakeWeaponItemAt; // [Dev] FakeWeaponItemAt: s after our first item read to send a fake sword item (0 off)
    int  devFakeWeaponType;
    int  devFakeWeaponAnyItem; // [Dev] FakeWeaponAnyItem: fall back to any unloaded PlayerWeapons item for the fake
    int  hotswapEnabled;      // [Hotswap] Enabled: the F11 item panel built into the ASI (hotswap/hs_coop.cpp)
    int  hotswapKey;          // [Hotswap] Key: virtual key that opens / closes the panel
    int  hotswapCount;
    int  hotswapCharProbe;    // [Hotswap] CharacterProbe: capture EntityBuilder builds (0x005FAC00) and list nearby NPC builder ids
    int  devCharControlAt;    // [Dev] CharacterControlAt: N s, re-wear Edward's own builder (needs [Hotswap] CharacterSwap=1)
    int  devCharWearAt;       // [Dev] CharacterWearAt: N s, wear [Dev] CharacterWear
    char devCharWear[64];     // [Dev] CharacterWear: nearest | a saved name | a hex builder id
    char devCharRestoreAt[32];// [Dev] CharacterRestoreAt: "45" or "45,80": Restore Edward at each
    int  hotswapCharSwap;     // [Hotswap] CharacterSwap: enable Wear / Restore Edward in the Characters tab
    int  devOutfitAt;         // [Dev] OutfitAt: N s after the first in-world tick, wear [Dev] Outfit through the hotswap queue
    char devOutfit[96];       // [Dev] Outfit: an outfit's game name (case-insensitive, exact or substring) or its row hex
    int  devGiveItemAt;       // [Dev] GiveItemAt: N s after the first in-world tick, give [Dev] GiveItem
    char devGiveItem[96];     // [Dev] GiveItem: an item's game name or row hex
    int  devGiveRebuild;      // [Dev] GiveRebuild: 1 = the GiveItem give is followed by the player rebuild (+Rebuild)        // [Hotswap] Count: default Count for Equip / Remove clicks
    int  devToolGrantKey;     // [Dev] ToolGrantKey: virtual key; one press grants each item of ToolGrantCat once (sync/darts)
    int  devToolGrantCat;
    int  devToolGrantAt;      // [Dev] ToolGrantAt: N s after the item list is first read, run the ToolGrantKey press once     // [Dev] ToolGrantCat: the InventoryItemSettings category granted
    int  devToolUnlock;       // [Dev] ToolUnlock: 1 list the tool progression entries, 2 also set Available (sync/darts)   // [Dev] FakeWeaponType: the WeaponType it replaces
    int  devLoadAsk;          // [Dev] LoadAsk: engine/puppet may queue resource loads (crashed live, s18)
    int  puppetWeapons;       // PuppetWeapons: the partner's own weapon meshes on its puppet (sync/puppetlook + engine/gear)
    int  dartObserve;         // DartObserve: berserk / sleep reaction applies logged and compared (sync/darts)
    int  puppetWeaponLoad;    // PuppetWeaponLoad: ask the loading thread for a partner weapon template not loaded here (engine/puppet)
    int  puppetWeaponMeshSwap;  // PuppetWeaponMeshSwap: set the partner template's mesh on the clone by hand (default 0: crash 008AF868)
    int  puppetWeaponTemplates; // PuppetWeaponTemplates: the partner's own weapon on its puppet from the item table (engine/itemtable)
    int  puppetWeaponItems;   // PuppetWeaponItems: the partner's worn weapon item ids, logged against ours (sync/puppetlook)
    int  swapHidePuppet;      // SwapHidePuppet: no partner puppet while our player is swapped (sync/avatar)
    int  swapKeepsWorld;      // SwapKeepsWorld: a new player Human in the same World is no world reload (core/tick)
    int  logGearSig;          // GearSig: '[GearSig]' lines, what tells worn weapons apart (engine/gear; read-only)
    int  logCollectProbe;     // CollectProbe: '[Collect]' lines (observe-only hooks 0x00A00FD0 / 0x019DB360, heap census)
    int  logHitFx;            // HitFx: the FX check's '[FX]' lines (observe-only hooks at 0x01260540 and 0x0182C0F0)
    // [Pilot] (DevTools build only)
    int  pilot;               // Enabled
    int  pilotKeepFocus;      // KeepFocus
    int  pilotPadIndex;       // PadIndex
    // [Dev] (DevTools build only)
    int  devWeatherCycleSec;  // WeatherCycleSec: DevTools, the host requests its next weather preset every N s (S-sea-soak W)
    int  devPvpTestHitSec;    // PvpTestHitSec: DevTools, the host sends a synthetic hit on the partner's ghost every N s
    int  devWorldTimeJumpSec; // WorldTimeJumpSec: DevTools, the host's clock jumps 3 h every N s
    int  devJackdawReserveOnly; // JackdawReserveOnly: DevTools, the partner's Jackdaw is built from the reserve spec only (S-reserve)
    int  devNavalTestHitSec;  // NavalTestHitSec: DevTools, the guest hits one bound AI hull through the host every N s
    int  devFactionProbeSec;  // FactionProbeSec: DevTools, faction sources and EnemyOf around our ship every N s
    int  devJoinDelayMs;      // JoinDelayMs: test rigs, a joiner sends its first HELLO this late (a late F8 join)
    int  devGhostNeutralAfterSec;   // GhostNeutralAfterSec: DevTools, the switch goes on N s after a ghost appears (S-ghostneutral)
    int  devGhostPlayerFlagAfterSec;   // GhostPlayerFlagAfterSec: DevTools, the ghost's player-ship byte set N s after it appears (S-ghostflag)
    int  devTargetProbe;      // TargetProbe: DevTools, scan up to N AI attackers of a ghost (and a control ship) for references to it
    int  devGhostFactionAfterSec;   // GhostFactionAfterSec: DevTools, the faction copy waits N s after the ghost appears (A/B)
    int  devObjectProbe;      // [Dev] ObjectProbe: engine/objsdk observe-only hooks list every runtime object the engine makes
    int  devObjectSpawnTest;  // [Dev] ObjectSpawnTest: N s after entering a world, clone nearby placed objects (engine/objsdk); F9/F10
    int  devSdkExamples;      // [Dev] SdkExamples: bitmask of the SDK example plugins (v2/sdk/examples, DevTools only)
    int  devSdkCensusSec;     // [Dev] SdkCensusSec: world census snapshot every N s (v2/sdk/examples/census.cpp, DevTools only)
    int  devSmokeWatch;       // SmokeWatch: DevTools, with SmokeSync=0 the smoke throw / daze watches still log (S-smoke arm 0)
    int  devReplicaWave;      // ReplicaWave: DevTools, a joiner pairs / announces none of its own bodies (S-wave: a replica wave)
    int  devShipFireTestSec;  // ShipFireTestSec: DevTools, each copy orders its own Jackdaw's broadside every N s (sides 0-3 in turn)
    int  devFortTestHitSec;   // FortTestHitSec: DevTools, the host hits the newest tower it saw every N s
    int  devNavalTestHitPct;  // NavalTestHitPct: DevTools, the test hit's damage in % of max (0 = 8)
    int  devBoardTestSec;     // BoardTestSec: DevTools, the guest fakes a boarding of a crippled bound hull N s after it reads crippled
    int  devNavalAiHitSec;    // NavalAiHitSec: DevTools, the host's nearest AI ship hits each partner's ghost every N s
    int  devRewardHostHitSec; // RewardHostHitSec: DevTools, the host hits every other ship the guest engages every N s (S-rewards)
    int  devRewardPlunderTestSec;   // RewardPlunderTestSec: DevTools, each copy sends a synthetic 100-reales plunder twice every N s
    int  devRewardGuestHitSec;      // RewardGuestHitSec: DevTools, the guest's Jackdaw hits one bound hull (a real engine event) every N s
    int  devPeerShipLookAfterSec;   // PeerShipLookAfterSec: DevTools, the look waits N s after a peer's first ghost (S-appearance control)
    int  devPeerShipLookRebuildSec; // PeerShipLookRebuildSec: DevTools, a ghost wearing the look is rebuilt every N s
    int  devShowPartnerAt;    // [Dev] ShowPartnerAt: N s after the puppet's first spawn, it stands 3 m in front of us (sync/avatar)
    int  devShowPartnerSecs;  // [Dev] ShowPartnerSecs: for S s (default 40: 4 placements x 10 s)
    int  devFakeRole;         // [Dev] FakeRole: which copy runs the test-rig fakes (0 both, 1 host, 2 guest)
    int  devPeerShipLookDropLast; // PeerShipLookDropLast: send our Jackdaw look without our last N group tags (sync/shiplook)
    int  devPeerShipLookTest; // PeerShipLookTest: DevTools, the sent key sequence is rotated by one (same set, another order)
    int  devPeerShipTest;     // PeerShipTest: phase 4b-E first-build test on the guest (dev/peership_test)
    int  devPuppetStress;     // PuppetStress: N build/add/remove cycles of a puppet body (0 = off)
};

const Config& Cfg();
void          LoadConfig(const char* iniPath);   // DllMain attach, before any hook
void          LogConfig();                       // after the logger starts: every key, value, source

}  // namespace v2

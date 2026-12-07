#include "config.h"
#include "log.h"

#include <windows.h>
#include <cstdio>
#include <cstring>

namespace v2 {
namespace {

Config g_cfg;
char   g_ini[MAX_PATH] = {};

enum Type : uint8_t { kInt, kStr };

struct Key {
    const char* section;
    const char* key;
    Type        type;
    int         defInt;
    const char* defStr;
    size_t      offset;
    size_t      cap;          // string capacity
    const char* evidence;     // why this default
    uint8_t     fromIni;      // set by LoadConfig
    uint8_t     bad;          // an int key whose ini text is not a number (the default is used)
};

#define I(sec, k, field, def, ev) { sec, k, kInt, def, nullptr, offsetof(Config, field), 0, ev, 0, 0 }
#define S(sec, k, field, def, ev) { sec, k, kStr, 0, def, offsetof(Config, field), sizeof(Config::field), ev, 0, 0 }

Key g_keys[] = {
    I("Display",  "Fullscreen",       fullscreen,       0,    "windowed for two copies on one PC (v1 s0-two-copy-rig)"),
    I("Display",  "Borderless",       borderless,       0,    "v1 default"),
    I("Launcher", "RequireArm",       requireArm,       0,    "v1: plain-game start stays inert when 1"),
    I("Launcher", "ArmWindowSec",     armWindowSec,     300,  "v1 default"),
    I("Boot",     "MultiInstance",    multiInstance,    1,    "v1 single-instance-guard-2026-11-15: two copies"),
    I("Boot",     "SkipIntroVideos",  skipIntro,        1,    "v1 install value"),
    I("Boot",     "AutoContinue",     autoContinue,     0,    "default 0 from 2026-12-07 (the owner: choose the save at the menu; was 1, the v1 install value): 1 = boot straight into the save (the test rigs set 1)"),
    I("Boot",     "AutoContinueSlot", autoContinueSlot, -1,   "v1 default"),
    I("Boot",     "NoPause",          noPause,          1,    "v1 InstallNoPauseHook (always installed)"),
    S("Net",      "Mode",             netMode,          "manual", "host | join | manual (same PC: copy 1 hosts, later copies join)"),
    S("Net",      "PeerIP",           peerIp,           "127.0.0.1", "a joiner's host, dotted IPv4 (same-PC rig)"),
    I("Net",      "PeerPort",         peerPort,         47801, "the host's LocalPort (a joiner binds an ephemeral port)"),
    I("Net",      "LocalPort",        localPort,        47801, "the port a host listens on (v1 code default)"),
    S("Net",      "BindIP",           bindIp,           "",   "any"),
    S("Net",      "JoinCode",         joinCode,         "",   "Mode=join: the host's lobby code XXXX-XXXX-XXXX (docs/design/lobby-code.md); a valid code overrides PeerIP/PeerPort, an invalid one leaves the link idle (nothing sent); empty = PeerIP/PeerPort"),
    I("Net",      "Upnp",             upnp,             1,    "Mode=host only: map UDP LocalPort on the router with UPnP-IGD (the next 9 ports on a 718 conflict), lease 7200 s renewed every 30 min, removed when the game window closes and at the next host start; v1 c9a8e07 H1-H3 on the owner's router (offline harness, not the game)"),
    S("Net",      "StunServer",       stunServer,       "stun.l.google.com:19302", "Mode=host only: the STUN server (host:port, port 3478 if none) asked through the game socket for the internet code, then every 25 s until a guest joins; empty = no outside contact (LAN code only); v1 c9a8e07"),
    I("Net",      "JoinerClock",      joinerClock,      0,    "2026-12-06 (two-machine run 1: the guest never built the host's body; the host's body of the guest stood still): 1 = a joiner's host time starts at 0 until its first clock sync and keeps its last synced offset across rejoins, and a step back over 1 s is taken instead of held. 0 = the joiner reads its own clock until the sync, and host time never runs back: a guest PC up longer than the host's froze its host time (run 1: 232833 s, 2.7 days)"),
    I("Net",      "VpnCode",          vpnCode,          0,    "2026-12-07 (the owner: the game copied the wrong code; two-machine run 1 and its retry: NO_STUN, the clipboard held the LAN code, the Radmin guest hung on joining): 1 = Mode=host with no good internet code (verdict not OK / PUBLIC) shares the first VPN-like adapter's code (Radmin, ZeroTier, Hamachi, Tailscale) in the title, on the clipboard and on F7"),
    I("Net",      "ClockSkewSec",     clockSkewSec,     0,    "test (DevTools builds only): seconds added to this copy's clock, to give two copies on one PC two PCs' clocks (run 1: the guest 232833 s ahead)"),
    I("Coop",     "Players",          players,          2,    "owner 2026-11-28: two now, N-ready; the host's value counts: 3-4 = it relays between guests (docs/v2/design/n-players.md), capped at 4"),
    I("Coop",     "Avatar",           avatar,           2,    "1 stream only, 2 + the peer's puppet: S-foot PASS 2026-11-28 (10 min, no crash), puppet stress 19 built 0 faults; default 2 by the owner 2026-11-29"),
    I("Coop",     "Guards",          guards,            2,    "0 off, 1 host-owned (sync/guards), 2 ownership (sync/owned): S-handover v4 PASS runs 10, 12, 13; S-combat-own PASS both directions (25, S5); default 2 by the owner 2026-11-29"),
    I("Coop",     "Combat",          combat,            0,    "phase 3c sync/combat (guard sight, alert); on after S-combat passes"),
    I("Coop",     "FighterTypeFallback", fighterTypeFallback, 0, "2026-12-07 (two-machine run 2, host log 5084: missing40=6 for 40 s, spawnlib wants 12 noSpec 11 built 0, ftype rej 20): with FighterType=1, a remote guard near our player whose fight type no spec or loose body here has gets one of another type (a wrong look, not an absent guard): SpawnLib falls back to any fighter spec, and the class + position pairing takes a body of another type after 4 s without one; [Stats] ownedtype fallback pick/pair; not yet verified"),
    I("Coop",     "FighterType",     fighterType,       0,    "2026-12-05 (the owner's bug 4: an agile replica for a regular guard): with Guards=2 the announce carries the guard's FSRFighterType (FightDataItem +0x3C, engine/npc FighterType); the class + position pairing (tier 2, merge) refuses a body of another known type and SpawnLib picks only specs whose bodies had that type (or unknown); [Own] type mismatch lines + ftype match/mismatch/rej stats; built, S-ftype pending"),
    I("Coop",     "PuppetBlendLerp", puppetBlendLerp,   0,    "2026-12-05 (pistol aim, play56: the owner's \"not completely accurate, can't handle high speed turns\"): the puppet's blend factors (the aim grid weights) interpolated between the two received anims around the render time, as the pose is splined; built, S-aim pending"),
    I("Coop",     "PuppetOverlay",   puppetOverlay,     0,    "2026-12-05 (the owner's bugs 2 and 7: the partner stuck aiming at the sky; sheathe / draw / aim not shown): the peer's layer-1 overlay (controller (1, 1), sent in the anim tail) targeted on its puppet, and every puppet layer-1 controller stopped by the engine's per-controller stop sub_4C7700 when the peer's layer 1 is idle; built, S-overlay pending"),
    I("Coop",     "PuppetGear",      puppetGear,        0,    "2026-12-06 (the owner's bug 7 remainder: the partner's equipment does not show): 2 s after the puppet spawns, the local player's bone-attached entities (worn weapons: Hierarchy father kind 2 on its SkeletonComponent) are instantiated (sub_527BA0), detached (father kind 0) and driven every tick onto the same bone of the puppet's skeleton (sub_75A3D0 x the weapon's local matrix). Shows the local loadout as worn at clone time (drawn/sheathed state not mirrored yet); S-gear PASS play69 asi 9814af10 2026-12-06: 5 clones per copy, self-check 0.000 m on 10/10, 0 missed drives in 10k, <= 1.31 m from the body through an 18 m walk, each player kept its 5 weapons, no crash in 6 min. 2 (2026-12-06, the owner: mirror the partner's drawn/sheathed state): also streams each worn weapon's WeaponType, Hierarchy kind/bone/local and hidden bit (kAvatarGear, on change <= 10 Hz + 1 Hz) and mirrors it on the clones matched by WeaponType; S-gear2 PASS play71 asi 9157416d 2026-12-06 by differential (host source poked: guest clone hid in 42 ms / unhid 51 ms, others untouched; bone 232 -> 227 moved it onto bone 227 at 0.000 m in 114 ms and back in 52 ms; 0 unmatched, 0 misses in 12k drives). A real draw is UNVERIFIED (the Havana checkpoint save gave no fight)"),
    I("Coop",     "PuppetNav",       puppetNav,         0,    "phase 3c: the guest's body gets a running nav service so guards can path to it (v1 PuppetNavService); on after S-combat passes"),
    // The five 3C keys below: on by the owner 2026-11-29 after S-combat-own runs 25 and S5 PASS with all five on, both
    // directions (docs/v2/evidence/combat-own-2026-11-29.md); they act only with Guards=2 (sync/owned.cpp Update)
    I("Coop",     "OwnCombat",       ownCombat,         1,    "phase 3C: Guards=2 hands a guard to the player fighting it (engagement claims, 12 s latch) and seeds the fight there; S-combat-own arm 1 PASS in runs 13, 19, 22, 23, 25, S2, S4, S5; arm 0 controls 14, 17, S3: 0 hits by owned guards"),
    I("Coop",     "OwnConflict",     ownConflict,       1,    "phase 3C: with OwnCombat, the seed waits for the released guard's AI, posts the stimuli then and lets its own reaction (CLReaction, bit 4) start the fight, ~2 s before the direct FM start + EnterFight; every S-combat-own arm 1 PASS (13 onward) ran with it"),
    I("Coop",     "ReplicaAliasKeep", replicaAliasKeep,  1,    "phase 3C: with Guards=2, a replica guard whose body shows another layer-0 action than the streamed one for 2 own updates plays the streamed one again at the owner's ratio (S-combat-own run 20 without it: C7 5 of 7; run 22 with it, capped at 3 tries: C1-C7 PASS)"),
    I("Coop",     "ReplicaHold",     replicaHold,       1,    "phase 3C: with Guards=2, a replica guard body that the scan reads more than 0.75 m off its plan gets a physics write (S-combat-own swap S1 without it: a body crept 4.17 m, FAIL; S2 with it: PASS)"),
    I("Coop",     "OwnRebody",       ownRebody,         1,    "phase 3C: with Guards=2, one of our NetIds that another machine owns gets a body here the way theirs do (pairing, replica spawn); S-rebody arm 0 FAIL (missing40 3-5) vs arm 1 PASS (0); S-combat-own run 24 without it FAIL C7R, run 25 with it PASS"),
    I("Coop",     "ReplicaBlind",    replicaBlind,      1,    "phase 3E (default 1 from 2026-11-30: S-stealth -Blind arm 0 and arm 1 PASS, 0 replica detections vs 1-12; S-shipped soak): with Guards=2, a guard body another machine owns (taken here) gets \"no player\" at the engine's three sight sites, the engine's own empty-handle path (0x0103D624, 0x0103D7A8, 0x0131EFDE), so it starts no perception or detection here (S-stealth: replica bodies started 1-12 detections per run); off with Combat=1 (its own chooser); on after S-stealth -Blind passes"),
    I("Coop",     "OwnNear",         ownNear,           1,    "phase 3D (default 1 from 2026-11-30: S-stealth rooftops arm 1 PASS 2 of 3, arm 0 PASS 2 of 2, S-shipped soak): with Guards=2, a guard within 30 m of a player and 5 m nearer to them than to its owner's player for 1 s goes to that player's machine (no near hand-over within 5 s of the last), so its detection runs natively there with that player's notoriety and zones; a detection start on its owner's player latches it 12 s; on after S-stealth passes"),
    I("Coop",     "AssassinPair",    assassinPair,      0,    "phase 3E (feat/combat-parity-3e, default 0 until S-assassin passes): with Guards=2, our player's assassination of a guard with a NetId (the engine's victim request 0x01411E80, a real one answered 1 or 2) goes to every peer, whose body of that guard is released and plays the victim's half (0x01411E80 replayed with the killer's puppet as the killer); the killer's copy runs the pair natively, no generic kill, no damage request applied while it runs (10 s)"),
    I("Coop",     "AssassinPairExact", assassinPairExact, 0, "fixes-2026-12-07 M1 (default 0 until S-assassin passes): with AssassinPair, the killer's puppet on the victim's copy runs the pair with the killer copy's own CanAssassinate outputs (a/b/type/side/f9/b8) instead of its local ones, so both copies play the same death variant (M1: host 9B67E2A8/A9 vs guest 9B67E2A6/A7, both type 77); its CanAssassinate still has to say yes"),
    I("Coop",     "PlayerStatus",    playerStatus,      0,    "2026-12-07 (default 0 until S-status passes): every copy sends its player's life and max life (CSrvPlayerHealth vt 0x0269BBF8 +0x5C/+0x5E, IDA 0x0115ACC0), dead (life <= 0), no player (loading) and a reload count to every peer at 2 Hz and on change; the partner's status is logged ([Status]) and kept for other modules"),
    I("Coop",     "MissionObserve",  missionObserve,    0,    "2026-12-07 quest sync step 1, a measurement (default 0): every copy reads its story mission (MissionManager 0x02AC1E8C, handle block +0x0C: instance, u64 ObjectID; the first live objective of instance+0x20, sub_67E760; pure reads) and sends it to every peer 1 Hz + on change; [Mission] lines and [Stats] mission count the windows the pair is in the same mission / objective. Nothing is applied"),
    I("Coop",     "HitFx",           hitFx,             0,    "phase 3E (default 0; FX check PASS 2026-12-06 on a player target, no hit sound yet): a native melee hit here (FightScope::SpawnBlood 0x0182C0F0) by our player or a guard we own on a synced body goes to every peer, which plays SpawnBlood's normal-hit FX (StartFX 0x01260540, getter 0x017FCBE0, at the target + 1.4 m) and the weapon's hit sound (0x00F9DDA0 / 0x006FC9A0) on its body of the target"),
    I("Coop",     "ReplicaSpawn",    replicaSpawn,      1,    "phase 3A: Guards=2 builds replica bodies through the SpawningManager (engine/spawnlib, v1 SpawnLib NPC path); S-handover run 6 crashed in a blob spec, skipped since; runs 7-13 no crash, v4 PASS 10, 12, 13; default 1 by the owner 2026-11-29"),
    I("Coop",     "GuardKeyBind",    guardKeyBind,      1,    "phase 3A: spawn-key capture (engine/spawnkey, 3 hooks); keyed guards bind by key on the guest; S-identity run 1 PASS (dock), Havana keys 12-54 % so pairing adds near key + position (run 5 P1 24/24); on in every S-handover / S-combat-own PASS; default 1 by the owner 2026-11-29"),
    I("Coop",     "AiShips",         aiShips,           1,    "phase 4a (default 1 from 2026-11-30: S-sea-ai PASS runs 18 and 28, G1 PASS runs 26 and 28, S-shipped soak): the host's AI ships on the guest (sync/ships: NetId stream, class binding, hull drive, the guest's naval-spawn decline); S-sea-ai runs 1-4 INVALID, not passed"),
    I("Coop",     "ShipReplay",      shipReplay,        1,    "phase 4a (default 1 from 2026-11-30, with AiShips): with AiShips, the guest builds a host ship it has no hull for through its own SpawningManager (engine/spawnlib ship path, v1 ShipSpawnReplay + SpawnLib with the private owner, late restore and spec redirect; v1 T8 7/7, T15 at sea, old-ship jumps 4/4 -> 0/4); not run in v2 yet"),
    I("Coop",     "BuildLock",       buildLock,         1,    "crash 0x0134E162 (default 1 from 2026-11-30: S-sea-ai -GuestFirst G1 PASS runs 26 and 28 vs 10 crashes in 10 contexts without it; S-shipped soak): the puppet build runs with the EntityBuilder binding context pointer 0x02AC3798 cleared and restored (its own root apply never sets it, so its handlers used the stale context of the engine's last apply: our replay ship in 7 of 7 S-sea-ai -GuestFirst crash records), and holds off the engine's applies on other threads meanwhile (engine/buildlock)"),
    I("Coop",     "ShipReplaySettleMs", shipReplaySettleMs, 15000, "crash 0x01A64ADA (S-sea-aboard run 1, 2026-11-30): the guest's ship replay fired a class-1 build 15 ms after a fast travel reloaded its world, and a class-1 ship faulted in its activation with no navigation service (the v1 naval-s0 crash); > 0 = after each world reload drop the queued ship wants and fire nothing (AI ships and the partner's Jackdaw) for this many ms; S-sea-aboard run 2 sets 15000; default from 2026-12-05: the owner's call without a further soak (S-sea-defaults runs 7-8 between them passed every check, 0 crash contexts in 110 min)"),
    I("Coop",     "PeerShip",        peerShip,          1,    "phase 4b: each copy streams its Jackdaw and keeps an engine-built Jackdaw for the partner's, driven from that stream (sync/peership; S-ghost-build PASS run 2, S-sea-ghost PASS run 1); default from 2026-12-05: the owner's call without a further soak (S-sea-defaults runs 7-8 between them passed every check, 0 crash contexts in 110 min)"),
    I("Coop",     "PeerShipDeck",    peerShipDeck,      0,    "phase 4b-2: with PeerShip, the partner's body aboard its ship is drawn at its deck pose (sent with the ship pose, same stamp) times the ghost's written pose, not at its own buffered world pose (v1 PuppetOnGhost: slip > 5 cm 20.6 % -> 5.2 %); its own update writes the ghost and then the body from one plan (S-sea-aboard run 1: the host's body lagged its ghost a frame, 5.31 %); S-sea-aboard PASS run 6"),
    I("Coop",     "PeerShipWater",   peerShipWater,     0,    "phase 4b-2: with PeerShip, the ghost keeps the partner's x, y and heading; its height is the local water plane under it plus our own Jackdaw's measured draft (same class; S-sea-aboard run 1: the copies' waves are out of phase, an EMA of the partner's height chased +-2.5 m), its tilt the plane normal (v1 ShipLocalWater, never run live there); S-sea-aboard PASS run 6"),
    I("Coop",     "PeerShipSails",   peerShipSails,     0,    "phase 4b-2: with PeerShip, the partner's ShipPhysicComponent RequestedState (SailState +0x314, which SailManager+0xBC copies each update; SteeringRatio +0x318; SpeedRatio +0x320) is written into its ghost's every frame, never into our own ship (the owner's 'sails tied' report on v1); GcLShip+0xCC read 0 on sailing player ships (S-sea-aboard run 1); S-sea-aboard PASS run 6"),
    I("Coop",     "WorldWeather",    worldWeather,      1,    "the guest's weather follows the host's: its random roll off (WorldAmbianceManager+0xB1), the host's season goal preset posted through the mission action's request (sub_434A90 on 0x027485B8); S-sea-soak W PASS (run 2, 2026-12-01: 290 of 291 lines, 3 host changes followed); default from 2026-12-05: the owner's call without a further soak (S-sea-defaults runs 7-8 between them passed every check, 0 crash contexts in 110 min)"),
    I("Coop",     "Naval",           naval,             1,    "phase 5a (2026-12-01): the host owns its AI ships' hulls; a guest hit on a bound hull is applied on the host's copy (the engine's own ShipDamageEvent, the guest's ghost as attacker), the hull, max and cripple flag ride the AI ship stream, and the guest's hull takes them through its own setter (cripple and sink transitions); an AI ship's hit on a partner's ghost goes to that partner only while that partner has hit that ship within 180 s (S-sea-defaults run 4: the host's AI ships fired at the guest's ghost unprovoked and the relay sank the guest); needs AiShips and PeerShip; S-naval run 4 PASS (2026-12-01: relay 15/15, mirror 418/427, 3/3 sinks shown, AI hits 23/23); default from 2026-12-05: the owner's call without a further soak (S-sea-defaults runs 7-8 between them passed every check, 0 crash contexts in 110 min)"),
    I("Coop",     "Boarding",        boarding,          1,    "phase 5b (2026-12-01): with Naval, a boarding started on either copy (the ship's statechart idx 49) crosses to the other: the boarding copy runs it alone (the guest stops driving and mirroring that hull; the host keeps its crippled ship), and its outcome (sink: the 0x04DEADE0 event; gone: the spawning request's release, as BoardingOver does) is applied on the other copy; S-board run 3 PASS (2026-12-01: start 25 ms, the host holds, outcome applied in 10 ms; a plumbing test, no real boarding yet); default from 2026-12-05: the owner's call without a further soak (S-sea-defaults runs 7-8 between them passed every check, 0 crash contexts in 110 min)"),
    I("Coop",     "SharedNotoriety", sharedNotoriety,   0,    "2026-12-01: one land and one naval wanted level for the pair (sync/notoriety): each copy sends its own level and points per kind on change (a version per change; ties go to the more wanted value), a newer one is applied through the engine's own routes (setter sub_126FAC0 with fx 1, release 1 as sub_1276F20 lowers; points-only through sub_13CEB80 as the crime paths add), only while the engine's validator sub_1271A30 accepts that kind (no mission lock mgr+377, no forced scope mgr+580, naval: at the ship); docs/v2/design/shared-notoriety.md; built, S-notoriety not run yet"),
    I("Coop",     "ShipRemoveByRequest", shipRemoveByRequest, 0, "crash 0x00539D6E (4b-2 run 5, S-board run 2, both after we removed a replay hull): 1 = the ships we built (replay hulls, the partner's ghost) are removed through their spawning request's release (the engine's own unspawn) instead of World::RemoveEntity; the bodies near a removed hull are logged either way; UNVERIFIED"),
    I("Coop",     "NavalMaxMirror",  navalMaxMirror,    1,    "2026-12-06 (docs/v2/STATUS.md Open: the guest's bound AI hulls kept their own max, S-rewards run 1: 10.0 where the host's is 350.0): with Naval, the guest writes the host's max hull through the ship's own max setter (GcLShip vtable 0x026A34E8 slot +0x130 = sub_121F2F0: +0xB4 = max(1, mx)) before the hull, every tick it differs, so sub_1225A10's cripple floor (settings+0x58 x max) and the HUD ratio (hull / max) match the host's; default 1 since 2026-12-06 (the owner): S-naval run 6 PASS with it on (4c8f695)"),
    I("Coop",     "PropCacheGuard",  propCacheGuard,    1,    "crash 0x00539D6E (S-sea-aboard run 5, S-board run 2, S-rewards run 2; each on the guest right after a replay-built hull): the NPC prop release sub_13EE7A0 uses a component cached at +0xB0 that is never refreshed; 1 = clear that cache before each state-4 call so the engine resolves it again; no crash with it on (defaults soaks: 80 releases re-resolved; S-rewards run 3: 56 replay builds, 26 releases, where run 2 without it crashed in the same function); UNVERIFIED that the cache is the fault; default from 2026-12-05 (later): the owner's call (\"whatever is best\")"),
    I("Coop",     "NavNullGuard",    navNullGuard,      1,    "crash 0x01A64ADA (S-sea-aboard run 1, S-ship-remove arm 0; 3 v1 records): a ship's navigation signal handler 0x01A64AD0 reads SSrvNavigation +0xEC before it is set (a ship activated without its navigation step, right after the guest's ship replay fired); 1 = return 0 there when it is null (the handler's own skip result); fired 0 times in the defaults soaks; default from 2026-12-05: the owner's call without a further soak (S-sea-defaults runs 7-8 between them passed every check, 0 crash contexts in 110 min)"),
    I("Coop",     "DeadListenerGuard", deadListenerGuard, 1, "crash 0x00519E66 (S-forts integration run 2026-12-05, host): a falling tower's state enter (sub_1A54760) broadcast to a guard replica body the engine had freed 50 s earlier; the event's listener call 0x0064A080 read the dead body's component list. 1 = that call skips a receiver that is clearly freed (no exe vtable or no component list) and returns 0, the engine's own answer for no receiver (engine/fight)"),
    I("Coop",     "SightOwnerRecheck", sightOwnerRecheck, 0, "crash 0x006F5F7E (S-assassin M1, 2026-12-07, host ctx 16056_1): sub_1039070 re-reads the sight owner at 0x010390CB after the 0x0101CAA0 gate passed it, and it was 0xFFFFFFFF; 1 = a bad owner there takes the gate's own skip path (loc_10392C2); counter recheck in [Stats] sense; not yet verified"),
    I("Coop",     "ActionNullGuard", actionNullGuard,   0,    "crash 0x00681AED (dry run try 3 arm f8, 2026-12-05, host, while the owner played the guest): AnimNode_Dispatch 0x00681980 calls an action node's +0x114 / +0x118 targets without a null test in its switch states 1, 3, 4, 6 (v1 action-lane family, src/deref_guard.cpp); 1 = a node with a null target goes to the switch's own default case, which tests both (engine/actguard, JmpDetour 0x00681AC9)"),
    I("Coop",     "HiredSync",       hiredSync,         0,    "2026-12-05 (the owner: sync the hireable dancers and brutes): a courtesan / mercenary (role 4 / 5) more than 6 m from its group spot or off its GcLGroupManipulation member list (a hire keeps it on the list: run 63) gets a NetId on that copy, owned there and never claimed away while away from its spot; the other copy pairs its body at that spot and drives it; within 3 m of the spot again, or over 50 m from that copy's player (left behind: the game despawns it), it is released (needs Guards=2)"),
    I("Coop",     "ReplicaDie",      replicaDie,        0,    "2026-12-05 (the owner's bugs 1 and 3: guards killed on one copy stand up again on the other; one death animation for all). 2 = the dead replica stays ours, copies its owner's own death action from the stream and holds its last frame (fallback: the recorded clip after 1.5 s; timeout 8 s); 1 = (play54: T-pose) with Guards=2, a replica body killed by its owner's report gets the engine's own Ground -> Dead switch after the death write (Die interface 99: CanDie 0x01D281B0, Die 0x01D7A930 -> Dead context 19, its own death action, ragdoll; no exit), instead of the recorded clip and the body taken back (it stood up ~2 s later, the Ground chart still running); falls back to the clip when the body is not in the Ground context; built, S-kills-own pending"),
    I("Coop",     "SmokeSync",       smokeSync,         0,    "2026-12-05 (the owner's bug 5): our player's smoke bomb (the engine's SmokeBomb_Spawn 0x01462DB0, cdecl(thrower, &pos)) goes to every peer, which spawns one at the same point through the same function, so the guards that copy owns are dazed there natively (sync/smoke; observe-only daze watch 0x0163E5E0 for the oracle); built, S-smoke pending"),
    I("Coop",     "PartnerMarker",   partnerMarker,     0,    "2026-12-01: the partner on the minimap and world map (sync/marker): the engine's own follow icon (type 0x29, the escort / follow NPC marker; sub_18661B0 keyed on the entity) on its body here, else on our ghost of its Jackdaw; S-marker run 1 PASS; seen 2026-12-01 (marker look 3: a blue ring with the distance on the HUD, on the minimap and on the world map)"),
    I("Coop",     "PeerShipLook",    peerShipLook,      1,    "2026-12-01: the partner's ghost Jackdaw wears the partner's ship customization (sails, figurehead, wheel, the upgrade parts the game models): each copy sends its Jackdaw's RowSelector group-tag keys (PlayerShipManager [0x04DEEDDC] +0x438 +0x1C; sync/shiplook, wire kPeerShipLook 1 Hz), the other gives its ghost's spawn params a RowSelector with them at +0x14 after the template, the engine's own player step (0x01309651..0x01309671; docs/v2/design/ghost-appearance.md); needs PeerShip; default 1 since 2026-12-06 (the owner): S-appearance run 4 PASS on play75 f00b221e (4193750)"),
    I("Coop",     "PeerShipFire",    peerShipFire,      0,    "2026-12-01: the partner's broadsides are fired by its ghost here, for the look (sync/shipfire: each copy notes its own Jackdaw's fire signal sub_18FC890 (the player's naval controller sub_1962290 and the order path), sends the side, and the other copy orders its ghost to fire that side with the engine's scripted order sub_11D4A50); the ghost's hits apply nothing here (engine/pvp drops hits by a ghost; the real ones are relayed by PvpShips / Naval); needs PeerShip; S-shipfire run 3 PASS (2026-12-01: captured 20/20 and relayed 20/20 each way, the ghosts fired 20/20 and 19/20); the shots on screen not seen yet"),
    I("Coop",     "GhostNeutral",    ghostNeutral,      1,    "2026-12-01: a detour on the AI ships' target filter (sub_1232260, the AI target picker sub_12323D0's only test) refuses a partner's ghost, so this copy's AI ships never take or keep it as a target (S-sea-defaults runs 4 and 6: the host's AI fired at the guest's ghost unprovoked and sank the host beside it; S-faction, S-ghostflag, S-ghostneutral runs 1-3: not faction, the player-ship byte, EnemyOf or the fire order; S-ghoststealth run 1: the attackers held the ghost at GcLShip +0x544); needs PeerShip; default from 2026-12-05: the owner's call without a further soak (S-sea-defaults runs 7-8 between them passed every check, 0 crash contexts in 110 min)"),
    I("Coop",     "GhostFaction",    ghostFaction,      0,    "2026-12-01: a partner's ghost takes the faction our own Jackdaw resolves to (sync/ghostfaction; ResolveFaction sub_133A4C0, on the path the ghost's own faction takes), so this copy's AI ships judge it as they judge our player ship (S-sea-defaults runs 4 and 6: the host's AI fired at the guest's ghost unprovoked and hit the host beside it); needs PeerShip; built, not run"),
    I("Coop",     "RegroupKey",      regroupKey,        0,    "2026-12-01: a virtual-key code (117 = F6; 0 = off); pressed while this game has focus and both players stand on the ground (context 4) in the same world, you are moved to the ground 1.2 m behind the partner's body here (sync/regroup: the engine's ground probe sub_47EC30 at that point, Entity::SetGlobalMatrixInternal on your player); refused with a logged reason when the partner is aboard a ship, not here, or its spot has no loaded ground; S-regroup run 2 PASS (2026-12-01: 7/7 moves 1.2 m from the partner, held; pressed through the DevTools pilot); the key path (foreground + GetAsyncKeyState) UNVERIFIED; at your wheel at sea the key moves your Jackdaw 80 m off the side of the partner's ship here (its ghost; refused within 150 m; Entity::SetGlobalMatrixInternal with physics on our ship): S-regroup-sea run 3 PASS (3/3 moves from 467-695 m arrived 82-95 m beside, held, wheel kept, player aboard)"),
    I("Coop",     "TravelFollow",    travelFollow,      0,    "2026-12-01: travel together (sync/travel, docs/v2/design/travel-together.md): 1 = every FastTravelEntry::Travel this copy makes (the world map's loadFastTravel sub_14BAF40, a mission's ActionFastTravel; detour 0x01A91BC0) is sent to the partner (its ReferenceEntity id, TargetWorld id, name), the partner in another world is logged (and with PartnerMarker its fast-travel point gets the follow icon when loaded here), TravelKey and RegroupKey (while the partner is in another world) take you to its last destination through the same Travel, when the map's own fast-travel check (sub_1431E10, replicated in engine/travel Allowed) says yes; 2 = as 1, and the partner's fast travels are followed at once; built, S-travel pending"),
    I("Coop",     "TravelKey",       travelKey,         0,    "2026-12-01: a virtual-key code (0 = off; needs TravelFollow >= 1): pressed while this game has focus, you fast-travel to the partner's last destination (while it is still in that world), else to the one fast-travel entry into its world (sync/travel GoToPartner); the key path (foreground + GetAsyncKeyState) UNVERIFIED like RegroupKey's"),
    I("Coop",     "SharedRewards",   sharedRewards,     0,    "2026-12-01 (docs/v2/design/shared-rewards.md): when both players hit an AI ship, both get the engine's own reward. Sink: the floating supply / survivors the sinking ship drops (drop state enters 0x01205B30 / 0x01205E20 pass only for no attacker or our own ship; a partner's ghost counts as us when we hit the ship within SharedRewardsWindowSec, so the host's copy drops too when the guest's relayed hit sank it; each copy rolls and drops once). Capture: the boarding copy's plunder (0x017F50E0 -> 0x017F1310) is sent to the partner, which gives the same items through the same engine give if it hit the ship within the window, once per (sender, seq); needs Naval (and Boarding to name a captured ship); built, S-rewards pre-registered"),
    I("Coop",     "SharedRewardsWindowSec", sharedRewardsWindowSec, 180, "SharedRewards: our own hit on a ship counts within this many seconds (the Naval AI-hit relay's 180 s engagement window)"),
    I("Coop",     "WalkPartnerShip", walkPartnerShip,   0,    "2026-12-01: stand on the partner's ghost Jackdaw while it sails, and leave it again (sync/walkship; docs/v2/design/walk-partner-ship.md). The engine carries a player through the physics hierarchy (HumanGround sub_16DE6A0 makes the CharacterController a child of the ship component it stands on; ShipPhysicComponent slot 47 sub_1C80420 -> sub_74F750 pushes the ship's motion into it), which the ghost's SetGlobalMatrixInternal writes already run; with the key our own Jackdaw stays ours (PlayerShip / AboardShip skip ghosts: the engine points m_IsOnShipEntity at the ghost we stand on), a ghost we ride is written by our tick only and kept beyond PeerShipRangeM, and its father's hierarchy update runs once more after the write (idempotent; counted); needs PeerShip; S-board-ghost pending"),
    I("Coop",     "Forts",           forts,             1,    "phase 5c (2026-12-01): each player's cannon hits on a naval fort's towers are replayed on the other copy (the engine's own NavalFortEvent DamageTower on the tower at that position, the partner's ghost as attacker), so both copies run the tower -> fort cascade from the same hits; needs PeerShip; built, not run (no fort reachable by the rig yet)"),
    I("Coop",     "FortCapture",     fortCapture,       1,    "2026-12-01: the land capture of a naval fort (sync/forts, docs/v2/design/forts.md s6): a copy whose fort turns friendly (the engine's own test sub_1B84CC0 goes 0 -> 1 across the data action ActionFortTowerManager::Execute sub_17F8BF0, seen on its vtable slot) tells the partner, which after 10 s, if its own copy of that fort is still hostile (its own data chain did not run, e.g. the commander's death did not reach it), sets the same target type on that fort's manager through the action's own writer sub_1B9B3E0 (a Faction target is set as None: the factions are not sent); needs Forts (inert without it); default 1 since 2026-12-06 (the owner): S-fortcapture-owner run 6 K0 K1 KS K3 True, FAIL on L only (the capture map pauses the host; fea56e1)"),
    I("Coop",     "WorldTime",       worldTime,         1,    "phase 6 (2026-12-01): the guest's time of day follows the host's (sync/worldtime: 1 Hz, the TimeOfDayManager setter sub_40D0C0 when off by > 0.02 h; a port of v1 TimeOfDaySync); S-world run 1 PASS (2026-12-01: 13/13 jumps followed, 74/74 held); default from 2026-12-05: the owner's call without a further soak (S-sea-defaults runs 7-8 between them passed every check, 0 crash contexts in 110 min)"),
    I("Coop",     "GuestShipTraffic", guestShipTraffic, 0,    "v1 owner-issues 2026-11-28 T1 PASS"),
    I("Coop",     "PuppetDelayMs",    puppetDelayMs,    100,  "v1 InterpDelayMs"),
    I("Coop",     "GuardDelayMs",     guardDelayMs,     150,  "v1 GuardInterpBuffer"),
    I("Coop",     "AiShipDelayMs",    aiShipDelayMs,    400,  "v1 s15: 400 ms 0.25 % vs 300 ms 5.0 %"),
    I("Coop",     "PeerShipRangeM",   peerShipRangeM,   1150, "S-sea-aboard run 3: the engine loses the AI-built ghost ~1.25 km from our ship (rebuilt every 5 s past it); kept to 1150 m, built within 1000 m (from 2026-12-01 within 750 m at most: S-sea-defaults run 5, builds at 811-925 m destroyed by the engine within 0.3 s)"),
    I("Coop",     "PeerShipKeepFar",  peerShipKeepFar,  0,    "S-sea-far run 1: the ghost is lost ~1.3 km out by its own spawning request's unspawn (sub_79B920 mode 4 -> client pass 0x5B2000 -> sub_5BF290 -> world remove); the request is queued by sub_5BCBE0 from the naval sub_1982900 / sub_1982940 (S-sea-far run 2: not sub_79B920); 1 = refuse that queueing for the ghost; INEFFECTIVE: far probes 2-4 refused nothing while the ghost kept being lost past ~1.35-1.55 km (another route queues it; open); keep 0"),
    I("Coop",     "PvpShips",         pvpShips,         0,    "owner 2026-11-30: the two players' Jackdaws can shoot and damage each other; a hit on the partner's ghost is not applied locally (ship damage handler 0x012295A0) but sent to its owner, whose copy replays it as the engine's own ShipDamageEvent on its ship; the owner's hull is mirrored onto the ghost; S-sea-pvp PASS run 1 (2026-12-01: 12/12 test hits relayed and applied, mirror 465/471); real cannon fire not run; default 0 (a mode the players choose)"),
    I("Coop",     "PeerShipDelayMs",  peerShipDelayMs,  250,  "v1 s15: 0.0 %"),
    I("Coop",     "SyncRadiusM",      syncRadiusM,      60,   "v1 install"),
    I("Coop",     "ShipSyncRadiusM",  shipSyncRadiusM,  1000, "v1 ShipRelevanceRadiusM"),
    S("Coop",     "AlertIds",         alertIds,         "8,257", "v1 conflict-gate-2026-11-17 s6 run 8"),
    I("Log",      "Level",            logLevel,         1,    "info"),
    I("Log",      "Detect",           logDetect,        0,    "S-stealth: '[Own] detect' lines for every guard detection start (installs the observe-only sight hooks with Guards=2)"),
    I("Log",      "Crowd",            logCrowd,         0,    "2026-12-05 (the owner: sync the hireable dancers and brutes): [Crowd] lines, once a second every NPC human within 25 m of our player (fighters or not) with kind / role / class / fight type / health / action / NetId, on change; read-only"),
    I("Log",      "Hire",             logHire,          0,    "2026-12-05 (dancers / brutes): [Hire] lines, once a second every GcLGroupManipulation coordinator logic (dump, then dword diffs, its +0x198 member list) and the dword diffs of courtesan / mercenary bodies within 40 m; read-only"),
    I("Log",      "Ctl",              logCtl,           0,    "bugs 2 and 7 (2026-12-05): [Ctl] lines, every action controller (key = channel | layer << 28) and its alias, of our player (tick) and of each puppet (its own update), on change, with host time"),
    I("Log",      "HitFx",            logHitFx,         0,    "3E FX check: '[FX]' lines (native SpawnBlood captures, StartFX hit-getter counts on our player, the puppets and recently hit guards, relay counts); installs the observe-only hooks"),
    I("Pilot",    "Enabled",          pilot,            0,    "DevTools only"),
    I("Pilot",    "KeepFocus",        pilotKeepFocus,   0,    "DevTools only"),
    I("Pilot",    "PadIndex",         pilotPadIndex,    0,    "DevTools only"),
    I("Dev",      "WeatherCycleSec",  devWeatherCycleSec, 0,  "DevTools only: with WorldWeather, the host requests its next season preset every N s (the guest must follow: S-sea-soak W)"),
    I("Dev",      "PvpTestHitSec",    devPvpTestHitSec, 0,    "DevTools only: with PvpShips, the host sends a synthetic round-shot hit on the partner's ghost every N s (S-sea-pvp)"),
    I("Dev",      "WorldTimeJumpSec", devWorldTimeJumpSec, 0, "DevTools only: with WorldTime, the host's clock jumps 3 h every N s (the guest must follow: S-world)"),
    I("Dev",      "NavalTestHitSec",  devNavalTestHitSec, 0,  "DevTools only: with Naval, the guest sends a synthetic hit (8 % of max) on one bound AI hull to the host every N s (S-naval)"),
    I("Dev",      "FactionProbeSec",  devFactionProbeSec, 0,  "DevTools only: every N s, both ships' faction sources and EnemyOf of the nearest AI ships toward our ship and toward the ghost (S-faction)"),
    I("Dev",      "GhostFactionAfterSec", devGhostFactionAfterSec, 0, "DevTools only: with GhostFaction, the copy waits N s after a ghost appears (the A/B inside one run, S-faction)"),
    I("Dev",      "GhostNeutralAfterSec", devGhostNeutralAfterSec, 0, "DevTools only: with GhostNeutral, the switch goes on N s after a ghost appears (the A/B inside one run, S-ghostneutral)"),
    I("Dev",      "GhostPlayerFlagAfterSec", devGhostPlayerFlagAfterSec, 0, "DevTools only: an experiment: N s after a ghost appears its GcLShip's player-ship byte (+0x398, IsPlayerShip) is set, to learn whether the AI spares the player's ship by it (S-ghostflag)"),
    I("Dev",      "TargetProbe",      devTargetProbe,   0,    "DevTools only: up to N AI ships that hit a ghost are scanned (entity, GcLShip, components, AI object and services) for the ghost's entity, handle, GcLShip or AI object, and one AI ship that did not hit it the same way (the control), to find the AI's target field (S-ghoststealth)"),
    I("Dev",      "ShipFireTestSec",  devShipFireTestSec, 0,  "DevTools only: with PeerShipFire, each copy orders its own Jackdaw's broadside (sub_11D4A50, sides 0-3 in turn) every N s, so the relay and the ghost's fire run without pad input (S-shipfire)"),
    I("Dev",      "FortTestHitSec",   devFortTestHitSec, 0,   "DevTools only: with Forts, the host posts a tower hit (10 % of max) by its Jackdaw on the newest tower it saw within 1 km every N s (S-fort)"),
    I("Dev",      "NavalTestHitPct",  devNavalTestHitPct, 0,  "DevTools only: NavalTestHitSec's damage in % of the ship's max hull (0 = 8)"),
    I("Dev",      "BoardTestSec",     devBoardTestSec,  0,    "DevTools only: with Boarding, N s after a bound hull reads crippled the guest posts its boarding sub-chart's start, 20 s later the end and a sink (S-board plumbing)"),
    I("Dev",      "NavalAiHitSec",    devNavalAiHitSec, 0,    "DevTools only: with Naval, the host sends a synthetic hit (3 % of max) by its nearest AI ship on each partner's ghost every N s (S-naval)"),
    I("Dev",      "RewardHostHitSec", devRewardHostHitSec, 0, "DevTools only: with SharedRewards, the host's own Jackdaw hits (1 % of max, the engine's event) every other AI ship the guest engages (targets numbered as seen; the even ones), every N s (S-rewards: the sink rule's two arms)"),
    I("Dev",      "RewardGuestHitSec", devRewardGuestHitSec, 0, "DevTools only: with SharedRewards, the guest's own Jackdaw hits the nearest bound AI hull (sticky while it floats; 100 % of max, override) every N s as a real engine event, which engine/pvp records as ours and relays to the host like a cannon hit (Dev.NavalTestHitSec sends a relay with no local event) (S-rewards)"),
    I("Dev",      "RewardPlunderTestSec", devRewardPlunderTestSec, 0,"DevTools only: with SharedRewards, every N s each copy sends a synthetic plunder of 100 reales (inventory type 1) twice: the host alternately for the guest's newest target and for a ship the guest never engaged, the guest for the ship it hit last (S-rewards: relay, rule, dedup)"),
    I("Dev",      "PeerShipLookAfterSec", devPeerShipLookAfterSec, 0, "DevTools only: with PeerShipLook, the look waits N s after a peer's first ghost; the builds before it are the control (S-appearance)"),
    I("Dev",      "PeerShipLookRebuildSec", devPeerShipLookRebuildSec, 0, "DevTools only: with PeerShipLook, a ghost wearing the partner's look is rebuilt every N s (S-appearance: the look after a rebuild)"),
    I("Dev",      "PeerShipLookTest", devPeerShipLookTest, 0, "DevTools only: with PeerShipLook, the sent key sequence is rotated by one (the same set, so the same look, another order): a ghost reading back the receiver's own selection is told apart (S-appearance)"),
    I("Dev",      "PeerShipTest",     devPeerShipTest,  0,    "DevTools only: phase 4b-E, two engine-built Jackdaws on the guest at sea (build, check, RemoveEntity, build, keep)"),
    I("Dev",      "PuppetStress",     devPuppetStress,  0,    "DevTools only: phase 2 spawn-fault test"),
};
#undef I
#undef S

bool Known(const char* section, const char* key) {
    for (const Key& k : g_keys) if (_stricmp(k.section, section) == 0 && _stricmp(k.key, key) == 0) return true;
    return false;
}

// R5: keys in the ini that v2 does not read are ignored, and reported once: a count per section at info, every name at
// debug. A v1 ini (358 keys) installed under v2 shows up here instead of silently half-applying.
void ReportUnknown() {
    if (!g_ini[0] || GetFileAttributesA(g_ini) == INVALID_FILE_ATTRIBUTES) return;
    static char secs[8192], body[65536];
    if (!GetPrivateProfileSectionNamesA(secs, sizeof(secs), g_ini)) return;
    unsigned total = 0;
    char summary[400] = {}; size_t used = 0;
    for (const char* s = secs; *s; s += strlen(s) + 1) {
        unsigned n = 0;
        if (GetPrivateProfileSectionA(s, body, sizeof(body), g_ini)) {
            for (const char* e = body; *e; e += strlen(e) + 1) {
                if (*e == ';' || *e == '#') continue;
                const char* eq = strchr(e, '=');
                char key[96] = {};
                strncpy_s(key, e, eq ? (size_t)(eq - e) : strlen(e));
                for (size_t i = strlen(key); i > 0 && (key[i - 1] == ' ' || key[i - 1] == '\t'); --i) key[i - 1] = 0;
                if (!key[0] || Known(s, key)) continue;
                ++n;
                LOGD("[Config] ignored [%s] %s\n", s, key);
            }
        }
        if (!n) continue;
        total += n;
        const int w = _snprintf_s(summary + used, sizeof(summary) - used, _TRUNCATE, "%s[%s] %u", used ? ", " : "", s, n);
        if (w > 0) used += (size_t)w;
    }
    if (total) LOGW("[Config] %u ini key(s) are not v2 keys and are ignored: %s\n", total, summary);
    else LOGI("[Config] no unknown ini keys\n");
}

}  // namespace

const Config& Cfg() { return g_cfg; }

void LoadConfig(const char* iniPath) {
    strncpy_s(g_ini, iniPath ? iniPath : "", _TRUNCATE);
    const bool have = g_ini[0] && GetFileAttributesA(g_ini) != INVALID_FILE_ATTRIBUTES;
    for (Key& k : g_keys) {
        char* field = (char*)&g_cfg + k.offset;
        char buf[128] = {};
        const DWORD n = have ? GetPrivateProfileStringA(k.section, k.key, "\x01", buf, sizeof(buf), g_ini) : 0;
        const bool present = have && !(n == 1 && buf[0] == '\x01');
        k.fromIni = present ? 1 : 0;
        if (k.type == kInt) {
            int v = k.defInt;
            if (present) {
                char* end = nullptr; const long p = strtol(buf, &end, 0);
                if (end != buf) v = (int)p; else k.bad = 1;
            }
            memcpy(field, &v, sizeof(v));
        } else {
            strncpy_s(field, k.cap, present ? buf : k.defStr, _TRUNCATE);
        }
    }
}

void LogConfig() {
    LOGI("[Config] %s (%u keys; '*' = from the ini)\n", g_ini[0] ? g_ini : "(no ini)", (unsigned)(sizeof(g_keys) / sizeof(g_keys[0])));
    for (const Key& k : g_keys) {
        const char* field = (const char*)&g_cfg + k.offset;
        if (k.type == kInt) LOGI("[Config] %c [%s] %s=%d  ; %s\n", k.fromIni ? '*' : ' ', k.section, k.key, *(const int*)field, k.evidence);
        else LOGI("[Config] %c [%s] %s=%s  ; %s\n", k.fromIni ? '*' : ' ', k.section, k.key, field, k.evidence);
        if (k.bad) LOGW("[Config] [%s] %s: the ini value is not a number; the default is used\n", k.section, k.key);
    }
    ReportUnknown();
}

}  // namespace v2

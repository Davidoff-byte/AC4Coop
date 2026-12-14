// sync/owned (owned.h): coop-model.md R-own-1..3 and R-own-6..7 on live guards ([Coop] Guards=2, GuardKeyBind=1).
//
// Identity (R-own-1, as measured 2026-11-29): a NetId per guard, allocated by the machine that first has the body
// (owner byte = its peer id) and announced with the body's class, position and spawn key (kGuardSpawned). Every other
// machine pairs one of its own bodies to it: the exact spawn key, else a key one cell away, else the nearest same-class
// body within 40 m that no other NetId's key claims (spawn keys are hints: Havana's blob specs differ per copy). A local
// fighter nobody announced gets a NetId of this machine after a grace (host 0.5 s, others 2 s, so the host announces
// first when both see one guard).
// Ownership (R-own-2/3): a body this machine has is Loaded into the ownership table (sync/owners) under its NetId; the
// table gives one owner per NetId (the announcer at first) and moves it by distance (claim 50 m, release 57 m) and on
// unload (R-own-7).
//   Owner: the body's own AI runs; pose, health and action stream as kGuard records (netId = the NetId); its life
//   changes go to the table (Outcome, R-own-6).
//   Replica: the body is taken (behaviour off, drive off) and driven from the owner's stream at host now - GuardDelayMs,
//   one writer (the body's own update); a SetLife on it becomes a damage request to the owner; the owner's death kills it.
// Unkeyed ship crews are paired like anyone else (class and position). Role edges log as "[Own] key <NetId> a -> b".
#include "owned.h"
#include "civ_policy.h"
#include "avatar.h"
#include "guard_wire.h"
#include "deck.h"
#include "../sdk/coop.h"
#include "../sdk/combat.h"
#include "kinds.h"
#include "owners.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/dbuf.h"
#include "../core/interp.h"
#include "../core/log.h"
#include "../core/crash_ctx.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../sdk/ai.h"
#include "../sdk/drive.h"
#include "../sdk/entity.h"
#include "../sdk/crowd.h"
#include "../sdk/spawn.h"
#include "../sdk/world.h"
#include "../net/net.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace v2::owned {
namespace {

constexpr int      kMax = 320;   // 2026-12-13: 192 -> 320 (CivMax 96 civilians beside the guards)
constexpr uint64_t kScanUs = 50000, kBindUs = 250000, kStatsUs = 5000000;
constexpr uint64_t kUnseenUs = 10000000;       // a body this machine's scan has not seen for 10 s is gone here
constexpr uint64_t kGraceHostUs = 500000, kGraceUs = 2000000;   // an unannounced local fighter gets our NetId after this
constexpr uint64_t kGraceNearLowUs = 4000000;   // ... a higher peer's, within 60 m of a lower peer's player
constexpr uint64_t kForgetUs = 30000000;       // an entry with no body here and no stream for 30 s is dropped
constexpr uint64_t kGhostUs = 5000000;         // ... 5 s when it is our own NetId (we announced it, we remove it)
constexpr float    kKeyPairM = 80.0f, kPosPairM = 40.0f;
// Merge radius for a same-class body of ours given to a lower peer's NetId. S-handover run 4 tried 60 m (absorb the
// guest's population into the host's): flapping rose to 20 changes on a key and the teleports broke the 1 m step, so
// it is back to run 3's 12 m; the missing bodies need replica spawns instead (coop-model.md 3A).
constexpr float    kAbsorbM = 12.0f;
constexpr int64_t  kExtrapUs = 100000;
constexpr float    kSnapM = 5.0f;
constexpr uint64_t kLatchUs = 12000000;        // R-own-4 engagement latch (= sync/combat kMinFightUs)
constexpr uint64_t kTrackUs = 60000000;        // S-combat-own C6/C7: "[Own] track" lines for 60 s after an engagement or a hand-away
constexpr uint32_t kTrackCap = 20000;          // track lines per session

struct Plan { std::atomic<uint32_t> seq{0}; HookMath::Transform m; uint32_t alias; uint16_t channel; int8_t layer; float ratio; uint8_t physics; uint8_t valid;
              uint8_t deck = 0; void* hull = nullptr; float lpos[3] = {}, lquat[4] = {}; };   // deck: [Coop] CrewDeck, m from hull x local at the write

struct Entry {
    // tick
    bool        used = false;
    uint32_t    id = 0;                       // NetId (allocator << 24 | counter); the ownership key
    uint8_t     alloc = 0;                    // the machine that announced it
    uint64_t    key = 0; uint8_t keyKind = 0xFF; uint16_t arch = 0; float annPos[3] = {};   // the announced descriptor
    int8_t      ftype = -1;                   // its owner's body's npc::FighterType ([Coop] FighterType; -1 unknown / gate off)
    uint8_t     civRole = 0;                  // [Coop] CivilianRelay: its civilian role (civ_policy.h), 0 = not a civilian
    uint8_t     hireRole = 0;                 // [Coop] HiredSync: 4 courtesan / 5 mercenary that left its group spot (0 = a guard)
    bool        annSpot = false;              // HiredSync: annPos is its group spot (the pairing centre)
    uint64_t    dropAtUs = 0;                 // HiredSync: removed by its announcer; dropped once its body is released (or then)
    bool        haveDesc = false;
    void*       ent = nullptr;
    uint32_t    handle = 0, svc = 0;
    uint64_t    lastSeenUs = 0, lastRxUs = 0, createdUs = 0;
    bool        loaded = false;
    uint8_t     pairedBy = 0;                 // 0 our own, 1 exact key, 3 key one cell away, 2 class + position
    own::Role   role = own::Role::Unowned;
    uint64_t    roleSinceUs = 0;
    sdk::ai::Guard snap{};
    bool        haveSnap = false;
    uint16_t    reportedHp = 0xFFFF;
    interp::Buffer buf;
    interp::Buffer deckBuf;                   // [Coop] CrewDeck: the owner's ship-local poses (deck::Ref deckRef)
    deck::Ref   deckRef{};
    bool        deckHidden = false;           // [Coop] CrewDeck: hidden here while its ship is not (yet) on this copy
    bool        jackdawCrew = false;          // [Coop] CrewKeep: seen standing on a player's Jackdaw (either role)
    uint64_t    deckShipUs = 0;
    uint8_t     deckOwnKind = 0; uint64_t deckOwnUs = 0;   // owner: the ship kind it stood on at the last Stream (host us)               // while hidden: when its ship turned up (it is shown once on that deck, <= 10 s)
    guardwire::Rx last{};
    bool        haveRx = false;
    // shared with the body's own update
    std::atomic<void*> human{nullptr};
    uint32_t    gen = 0;
    std::atomic<int> want{0};                 // 1 drive (replica), 2 release (owner, or nobody)
    std::atomic<int> life{0};                 // 0 alive, 1 kill requested, 2 dying, 3 corpse, 6 dying as its owner (ReplicaDie=2)
    uint64_t    dieUs = 0, dieStableUs = 0; uint32_t dieAlias = 0, deathFrom = 0, dieSeen = 0; int dieMiss = 0; bool dieClip = false;   // ReplicaDie=2
    uint32_t    dieOwn = 0; uint64_t dieOwnUs = 0; int dieReplays = 0;   // ReplicaDie=2: the body's own ended action (RD run 1)
    int         ctxRc = 0;                    // ReplicaDieContext: npc::DeadContext result at the death report (0 not tried)
    std::atomic<uintptr_t> holdAc{0};         // ReplicaDieHold: the ActionComponent npc::HoldDead holds (0 none); set by its own update
    std::atomic<int> lost{0};
    Plan        plan;
    // the body's own update
    bool        taken = false;
    uint32_t    lastAlias = 0;
    float       actual[3] = {};
    int         dyingUpdates = 0;
    uint32_t    applies = 0;
    // replica spawn (tick)
    uint64_t    noBodyUs = 0;                 // since when this remote guard is near our player with no body here
    uint64_t    unloadAtUs = 0;               // body freed: the table hears "unloaded" only at this time (a replacement may pair first)
    uint64_t    lastBodyHostUs = 0;           // host time this machine last saw its body
    // combat by ownership ([Coop] OwnCombat, coop-model.md R-own-4/5)
    uint64_t    engagedUs = 0;                // host time our player last fought it (our hit, our focus, its focus on us)
    uint8_t     engagedBy = 0;                // 1 our hit, 2 our fight focus, 3 its focus on our player
    bool        seedPending = false;          // tick: post the seeding stimuli from our player (R-own-5)
    std::atomic<void*> guardFocus{nullptr};   // its own update: its fight's focus body while it fights
    std::atomic<int>   fightSeed{0};          // 1 = its own update enters a fight with our player once; 2 done
    std::atomic<int>   seedResult{0};         // 1 EnterFight ok, 2 already fighting, 3 refused
    std::atomic<uint32_t> guardPath{0};       // its own update: path[2] << 16 | path[4] (163 fight, 173 attack)
    uint64_t    fightLogUs = 0;               // tick: last S-combat-own diagnostic line for it
    uint32_t    releasedUpdates = 0;          // its own update: updates since our last Release of it
    bool        fmStarted = false;            // its own update: StartFightFM called for this seed
    std::atomic<int> fmStartOk{0};            // 1 called, 2 refused (no world / FM); the tick logs and clears it
    std::atomic<int> engagedNow{0};           // tick: our player fought it within the latch (its own update reads it)
    uint32_t    deadPathUpdates = 0;          // its own update: updates with path 0 since the seed
    uint32_t    unstickTries = 0;             // its own update: take-release-reseed tries this engagement
    std::atomic<int> unstickDone{0};          // its own update -> tick: tries made (logged)
    std::atomic<int> stimDue{0};              // OwnConflict: 1 its own update saw its AI run after the release (the tick posts the stimuli), 2 posted
    uint32_t    reactWait = 0;                // its own update: updates since the stimuli, waiting for its native reaction
    std::atomic<uint32_t> ownUpdates{0};      // its own update: calls (S-combat-own diagnostics: does its update still run)
    uint32_t    ownUpdatesLogged = 0;         // tick: ownUpdates at the last fight line
    std::atomic<uint32_t> playedAlias{0};     // its own update -> tick: the alias the replica drive last played (track lines)
    uint32_t    keepMiss = 0;                 // its own update: updates its body showed another action than the streamed one (ReplicaAliasKeep)
    uint32_t    keepFails = 0;                // its own update: tries in a row that did not hold, for the current streamed alias
    bool        keepAsked = false;            // its own update: the last check played the streamed alias again
    uint64_t    trackUntilUs = 0;             // tick: host time until which "[Own] track" lines are logged (S-combat-own C6/C7)
    uint64_t    detectUs = 0;                 // tick: host time of its last detection start on our player here (OwnNear latch)
    uint32_t    sightN = 0, sightOurs = 0, sightSees = 0;   // tick: sight retargets since the last "[Own] sight" line (Log.Detect)
    uint64_t    sightLogUs = 0;
    sdk::ai::Aware aware{};               // tick: its last awareness markers here (Log.Detect, "[Own] aware" lines)
    bool        haveAware = false;
    // 3E AssassinPair: 0 none; 1 the victim's half is wanted (its own update releases a taken body); 2 released, the replay
    // runs on the next own update; 3 the pair runs natively here (our player's kill, or the replay answered 1): no drive,
    // no generic kill, no damage request applied; 4 the replay was refused (the tick logs it and resumes the normal path)
    std::atomic<int> pair{0};                 // review 2026-12-05 (S7): 5 = one thread claimed 2 (CAS) and runs it; it ends 3 or 4
    sdk::combat::assassin::Params pairP{};
    uint8_t     pairPeer = 0;                 // the killer's machine (its puppet is the killer here)
    uint64_t    pairUs = 0;                   // host time the pair began here
    std::atomic<int> pairAnswer{0};           // its own update -> tick: 1 replayed, -1 no puppet, other = the victim AI's answer
    bool        pairLogged = false;
    // S-assassin run 5: the victim's half alone held its body in the pose (stage 9) and never died: the killer's half deals
    // the death. So the killer's puppet runs the engine's whole sequence (sdk::combat::assassin::Assassinate) in fight mode.
    std::atomic<void*> pairBody{nullptr};     // tick -> the puppet's own update: the released victim body
    std::atomic<int> pairNoPuppet{0};         // tick: 1 = no puppet in fight mode within 1 s, the victim's half alone
    std::atomic<int> pairKillerStep{-1};      // the puppet's own update: Assassinate's step (-1 not run)
    std::atomic<uint32_t> pairKillerType{0};
    bool        pairFight = false;            // tick: we put the killer's puppet in fight mode for this pair
};
Entry g_e[kMax];

// Local fighters no entry holds yet, with when this machine first saw each (the allocation grace).
struct Loose { void* ent; uint64_t firstUs, lastUs; };
Loose    g_loose[kMax];
int      g_nLoose = 0;

own::Table* g_tablePtr = nullptr;
std::atomic<void*> g_myEnt{nullptr};            // our player's entity (tick-published, read by guard own updates)
uint32_t c_engHit = 0, c_engFocus = 0, c_engTheirs = 0, c_engClaims = 0, c_seeds = 0, c_seedStim = 0, c_seedOk = 0,
         c_seedFighting = 0, c_seedRefused = 0, c_seedNoFsm = 0, c_hitLogs = 0, c_fmStarts = 0, c_unsticks = 0, c_seedNative = 0;
uint32_t g_lastHits = 0;
uint8_t  g_self = own::kNone;
uint32_t g_counter = 0, g_gen = 0;
bool     g_up[net::kMaxPeers] = {};
uint64_t g_lastScanUs = 0, g_lastBindUs = 0, g_lastStatsUs = 0;
std::atomic<uint32_t> g_reasserts{0};   // ReplicaAliasKeep: streamed actions played again on a replica body (own updates)
std::atomic<uint32_t> g_keepGaveUp{0};  // ReplicaAliasKeep: streamed aliases left after kKeepFails tries that did not hold
uint32_t s_how[6] = {};               // replica plan samples by interp::How (hold/lin/spl/step/ext), 3E delay A/B
uint32_t s_deckStaleHull = 0;   // [Coop] CrewDeck: writes skipped, the plan's hull is no longer the ship's
uint32_t s_deckTx = 0, s_deckPlans = 0, s_deckNoHull = 0, s_deckHides = 0, s_deckShowLate = 0, s_deckClaimHeld = 0;   // [Coop] CrewDeck
uint32_t s_holdWrites = 0;              // ReplicaHold: physics writes because the scanned body was > kHoldM off its plan
constexpr float kHoldM = 0.75f;
constexpr uint32_t kKeepFails = 3;
sdk::ai::Guard g_scan[kMax];
int      g_nScan = 0;

std::atomic<uint32_t> s_dieCopy{0}, s_dieFrozen{0}, s_dieClip{0}, s_dieTimeout{0}, s_dieReplay{0};   // ReplicaDie=2
std::atomic<uint32_t> s_ctxEntered{0}, s_ctxNotDead{0}, s_ctxRefused{0};   // ReplicaDieContext
uint32_t s_typeMatch = 0, s_typeMismatch = 0, s_typeRej = 0, s_typeLines = 0, s_typeFbPair = 0;   // [Coop] FighterType (bug 4)
uint32_t s_edges = 0, s_alloc = 0, s_pairExact = 0, s_pairNear = 0, s_pairPos = 0, s_pairFail = 0, s_tx = 0, s_rx = 0,
         s_rxNotReplica = 0, s_rxWrongSender = 0, s_full = 0, s_dmgReq = 0, s_reported = 0, s_shown = 0, s_unloads = 0,
         s_reloads = 0, s_forgot = 0, s_annRx = 0, s_annTx = 0, s_merged = 0, s_roleSync = 0, s_spawnWants = 0, s_spawnAttached = 0,
         s_spawnOrphans = 0, s_spawnReused = 0;
uint32_t s_helloTx = 0, s_helloRx = 0, s_helloDropped = 0, s_helloResent = 0;   // OwnJoinResync
std::atomic<uint32_t> s_blocked{0}, s_postDropped{0};
float    s_stepMax = 0; uint32_t s_steps = 0, s_stepsOver1 = 0;

Entry* ById(uint32_t id) { for (Entry& e : g_e) if (e.used && e.id == id) return &e; return nullptr; }
Entry* ByEnt(void* ent) { for (Entry& e : g_e) if (e.used && e.ent == ent) return &e; return nullptr; }
Entry* NewEntry() { for (Entry& e : g_e) if (!e.used) return &e; ++s_full; return nullptr; }
uint32_t s_killLines = 0;
// 3E AssassinPair counters (AssassinTick, OnAssassin; the "[Stats] asn" line)
uint32_t s_asnSeen = 0, s_asnTests = 0, s_asnOurs = 0, s_asnTx = 0, s_asnRx = 0, s_asnNoBody = 0, s_asnReplayOk = 0, s_asnReplayNo = 0,
         s_asnLines = 0;
uint32_t s_rebodyPaired = 0;   // OwnRebody: our own NetIds another machine owns that got a body here by pairing
uint32_t s_detects = 0, s_detectOurs = 0, s_detectNoEntry = 0, s_detectLatched = 0, s_detectDropped = 0;   // detection starts (DetectTick)
std::atomic<uint32_t> s_blinded{0};   // ReplicaBlind: sight answers withheld from replica bodies (engine threads)
constexpr uint32_t kKillLineCap = 600;   // S-kills-own lines (deaths, damage requests) per session
const char* RoleName(own::Role r) { return r == own::Role::Owner ? "owner" : r == own::Role::Replica ? "replica" : "unowned"; }
float Dist2(const float a[3], const float b[3]) { const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2]; return dx * dx + dy * dy + dz * dz; }

// ---- [Coop] HiredSync: dancers (courtesans, role 4) and brutes (mercenaries, role 5), sub_1406C70 ---------------------
// At its group spot (in a GcLGroupManipulation member list, engine/coord Members) a body is nobody's: each copy's own AI
// keeps it there and no NetId is given. Once it leaves the spot on a copy (hired, or joining that copy's fight), that copy
// gives it a NetId and owns it, pinned (HoldEngaged refuses every claim while it is away from its spot); the other copy pairs
// its own body of that spot (same role, same fight type, within 40 m of the spot) and drives it. Back at its spot on the
// owner, the NetId is removed and the other copy releases its body to its AI.
constexpr uint64_t kSpotUs = 500000, kDropUs = 1500000;
sdk::combat::coord::Member g_spot[128]; int g_nSpot = 0; uint64_t g_spotUs = 0;
struct HireMemo { void* ent; uint16_t arch; float spot[3]; };
HireMemo g_memo[96]; int g_nMemo = 0;
uint32_t s_hireAlloc = 0, s_hireBack = 0, s_hireBehind = 0, s_hirePaired = 0, s_hireDrop = 0, s_hireDropLate = 0, s_hireHeld = 0, s_hireLines = 0;
bool IsHireRole(uint8_t role) { return role == 4 || role == 5; }
const sdk::combat::coord::Member* AtSpot(void* ent) { for (int i = 0; i < g_nSpot; ++i) if (g_spot[i].ent == ent) return &g_spot[i]; return nullptr; }
// At home = in a member list and near that spot (2026-12-06, run 63: a plain hire keeps the dancers in the member list while
// they follow the player 45 m away; play60's list emptied only when the group dissolved, state 0003004A). Claimed past
// kAwayM, released within kHomeM: the gap keeps a follower standing near its spot from flapping.
constexpr float kAwayM = 6.0f, kHomeM = 3.0f, kLeashM = 50.0f;
const sdk::combat::coord::Member* Home(void* ent, float r) {
    const sdk::combat::coord::Member* m = AtSpot(ent);
    float p[3];
    if (!m || !sdk::entity::Position(ent, p)) return m;
    return Dist2(p, m->spot) <= r * r ? m : nullptr;
}
// Bodies a peer released (its follower went home or was left behind there): not hired here, so this copy's AI walks them
// home; never claimed as ours on the way, only once they were home again.
void* g_released[32]; int g_nReleased = 0;
void MarkReleased(void* ent) { if (ent && g_nReleased < 32) g_released[g_nReleased++] = ent; }
bool ReleasedAway(void* ent) {
    for (int i = 0; i < g_nReleased; ++i) {
        if (g_released[i] != ent) continue;
        if (Home(ent, kHomeM)) { g_released[i] = g_released[--g_nReleased]; return false; }
        return true;
    }
    return false;
}
const HireMemo* MemoOf(void* ent) { for (int i = 0; i < g_nMemo; ++i) if (g_memo[i].ent == ent) return &g_memo[i]; return nullptr; }
void RefreshSpots(uint64_t nowUs) {
    if (nowUs - g_spotUs < kSpotUs) return;
    g_spotUs = nowUs;
    g_nSpot = sdk::combat::coord::Members(g_spot, 128);
    for (int i = 0; i < g_nSpot; ++i) {   // remember each member's spot and its tag there (the tag goes 0 when it leaves)
        HireMemo* m = nullptr;
        for (int k = 0; k < g_nMemo && !m; ++k) if (g_memo[k].ent == g_spot[i].ent) m = &g_memo[k];
        if (!m) { if (g_nMemo < 96) m = &g_memo[g_nMemo++]; else { memmove(g_memo, g_memo + 1, sizeof(HireMemo) * 95); m = &g_memo[95]; } }
        m->ent = g_spot[i].ent; memcpy(m->spot, g_spot[i].spot, sizeof(m->spot));
        const uint16_t a = sdk::entity::ArchOf(g_spot[i].ent);
        if (a) m->arch = a;
    }
}

// [Coop] CrewDeck hide / show. Entity::SetIsHidden (sub_50EA80, IDA 2026-12-10) ends with lock xadd on *(ent+0x68)+4
// (0x0050EAF9): S-crewdeck arm 1 run 2 faulted there on a replica built just after a world reload, +0x68 = 0x80000000.
// Only a body that is still ours (StillIs), of this world, in the world (+0x5C set) and whose +0x68 record is readable.
bool SafeHide(Entry& e, int hidden) {
    if (!e.ent || e.gen != tick::WorldGen() || !sdk::entity::StillIs(e.handle, e.ent)) return false;
    const uintptr_t w = mem::ReadOr<uintptr_t>((uintptr_t)e.ent + 0x5C, 0), rec = mem::ReadOr<uintptr_t>((uintptr_t)e.ent + 0x68, 0);
    if (!w || !rec || (rec & 3) || !mem::Readable((const void*)rec, 0xC)) return false;
    CrashCtx::Crumb("deck hide", (uint32_t)(uintptr_t)e.ent, (uint32_t)hidden);
    ((Entity*)e.ent)->SetIsHidden(hidden);
    return true;
}

// [Coop] CrewKeep: bodies our spawn library built for a replica (AttachBuilt). Such a body is never allocated as ours:
// once no replica holds it (its NetId ended, the build was orphaned, the body was released) it is hidden and left out
// of the scan, so it neither stands about nor walks to our own crew spots (live 2026-12-12 s6: 7 Adewales).
struct Built { void* ent; uint32_t handle; };
constexpr int kBuiltMax = 256;
Built    g_built[kBuiltMax];
int      g_builtN = 0;
void*    g_quar[kBuiltMax];
int      g_quarN = 0;
uint32_t s_keepHeld = 0, s_quarHidden = 0, s_quarSkipped = 0;
void NoteBuilt(void* ent) {
    if (!Cfg().crewKeep || !ent) return;
    for (int i = 0; i < g_builtN; ++i) if (g_built[i].ent == ent) return;
    if (g_builtN == kBuiltMax) { memmove(g_built, g_built + 1, sizeof(Built) * (kBuiltMax - 1)); --g_builtN; }
    g_built[g_builtN++] = Built{ ent, sdk::entity::HandleOf(ent) };
}
bool IsBuilt(void* ent) {
    for (int i = 0; i < g_builtN; ++i)
        if (g_built[i].ent == ent) return sdk::entity::StillIs(g_built[i].handle, ent);   // a freed address reused by the engine is not ours
    return false;
}
bool IsQuar(void* ent) { for (int i = 0; i < g_quarN; ++i) if (g_quar[i] == ent) return true; return false; }
void Quarantine(void* ent) {   // same checks as SafeHide
    if (!ent || IsQuar(ent) || g_quarN == kBuiltMax) return;
    const uint32_t h = sdk::entity::HandleOf(ent);
    if (!sdk::entity::StillIs(h, ent)) return;
    const uintptr_t w = mem::ReadOr<uintptr_t>((uintptr_t)ent + 0x5C, 0), rec = mem::ReadOr<uintptr_t>((uintptr_t)ent + 0x68, 0);
    if (w && rec && !(rec & 3) && mem::Readable((const void*)rec, 0xC)) {
        CrashCtx::Crumb("quarantine hide", (uint32_t)(uintptr_t)ent, 1);
        ((Entity*)ent)->SetIsHidden(1);
        ++s_quarHidden;
    }
    g_quar[g_quarN++] = ent;
}
void PruneQuar() {   // freed by the engine: forget (their addresses get reused)
    int n = 0;
    for (int i = 0; i < g_quarN; ++i) if (IsBuilt(g_quar[i])) g_quar[n++] = g_quar[i];
    g_quarN = n;
}


// ---- [Coop] CivilianRelay (docs/v2/design/civilian-relay.md, civ_policy.h) ---------------------------------------------
// The host names every civilian within CivRadiusM of a remote player and owns it for good (KeepOwner: no claim, no
// hand-over on unload); the guest pairs one of its own civilians to each and drives it like a replica guard. The guest's
// own civilians that no NetId took are hidden inside the shared area (never removed: removal of a civilian's CharacterAI
// is the R6 crash family, docs/v2/re/r6-statechart.md) and shown again when it is left.
constexpr uint64_t kCivAnyUs = 3000000;        // a host civilian unpaired this long takes any civilian body, not only its class
constexpr uint64_t kCivHideGraceUs = 3000000;  // a loose guest civilian is hidden after this long unpaired in the shared area
constexpr float    kCivShowMarginM = 15.0f;
constexpr float    kCivKeepMarginM = 10.0f;    // host: a civilian NetId is removed past CivRadiusM + this from every remote player
bool CivOn() { return (Cfg().civilianRelay != 0 || Cfg().animalRelay != 0) && Cfg().guards == 2; }   // the lane (civilians and / or animals)
bool Relayed(int role) { return Cfg().guards == 2 && civ::IsRelayedRole(role, Cfg().civilianRelay != 0, Cfg().animalRelay != 0); }
int  CivCount() { int n = 0; for (const Entry& e : g_e) if (e.used && e.civRole && e.alloc == g_self) ++n; return n; }
float    g_remote[net::kMaxPeers][3]; int g_nRemote = 0;   // remote players' positions at the last scan
uint32_t g_scanNo = 0;
uint32_t s_civHeld = 0, s_civPairSame = 0, s_civPairAny = 0, s_civLines = 0, s_civAlloc = 0, s_civTx = 0, s_civFar = 0,
         s_civHides = 0, s_civShows = 0, s_civHideFail = 0,
         s_civTxNear = 0, s_civTxMid = 0, s_civTxFar = 0,     // records sent per distance tier (civ_policy.h StreamPeriod)
         s_civNoHideCap = 0, s_civNoHideNearMe = 0, s_civShowNearMe = 0, s_civAllocBurst = 0;
constexpr int kCivAllocPerPass = 16;   // new civilian NetIds per 250 ms pair pass (the reliable window holds 256 events)
constexpr int kCivHidesPerTick = 2;    // guest hides per 250 ms CivTick
struct CivHidden { void* ent; uint32_t handle; uint32_t gen; };
constexpr int kCivHiddenMax = 128;
CivHidden g_civHidden[kCivHiddenMax]; int g_civHiddenN = 0;
// Entity::SetIsHidden with the SafeHide checks (CrewDeck run 2: 0x0050EAF9 on a body whose +0x68 record was bad).
bool CivSetHidden(void* ent, uint32_t handle, int hidden) {
    if (!ent || !sdk::entity::StillIs(handle, ent)) return false;
    const uintptr_t w = mem::ReadOr<uintptr_t>((uintptr_t)ent + 0x5C, 0), rec = mem::ReadOr<uintptr_t>((uintptr_t)ent + 0x68, 0);
    if (!w || !rec || (rec & 3) || !mem::Readable((const void*)rec, 0xC)) return false;
    CrashCtx::Crumb("civ hide", (uint32_t)(uintptr_t)ent, (uint32_t)hidden);
    ((Entity*)ent)->SetIsHidden(hidden);
    return true;
}
bool CivIsHidden(void* ent) { for (int i = 0; i < g_civHiddenN; ++i) if (g_civHidden[i].ent == ent) return true; return false; }
void CivShow(void* ent) {
    for (int i = 0; i < g_civHiddenN; ++i) {
        if (g_civHidden[i].ent != ent) continue;
        if (g_civHidden[i].gen == tick::WorldGen() && CivSetHidden(ent, g_civHidden[i].handle, 0)) ++s_civShows;
        g_civHidden[i] = g_civHidden[--g_civHiddenN];
        return;
    }
}
void CivShowAll() {
    for (int i = 0; i < g_civHiddenN; ++i)
        if (g_civHidden[i].gen == tick::WorldGen() && CivSetHidden(g_civHidden[i].ent, g_civHidden[i].handle, 0)) ++s_civShows;
    g_civHiddenN = 0;
}

void Reset(Entry& e) {
    if (e.deckHidden) SafeHide(e, 0);   // [Coop] CrewDeck: never leave a body hidden
    // [Coop] CoopClasses: a body leaves the class when it leaves co-op's table, not at a hand-back (a handed-back body is
    // still followed: its owner streams it, and Take may drive it again). Only a live body of this world: a freed one went
    // back to its engine vtable in its own destructor.
    if (void* h = e.human.load(std::memory_order_acquire); h && e.ent && e.gen == tick::WorldGen() && sdk::entity::StillIs(e.handle, e.ent))
        sdk::coop::Release(h);
    if (const uintptr_t ac = e.holdAc.exchange(0)) sdk::ai::UnholdAc(ac);   // ReplicaDieHold: the NetId ends here
    if (e.used && e.role != own::Role::Unowned && s_edges < 800) {   // the NetId ends here: close its timeline
        ++s_edges;
        LOGI("[Own] key %016llX %s -> unowned epoch 0 host %llu us (entry dropped)\n", (unsigned long long)e.id, RoleName(e.role),
             (unsigned long long)net::HostNowUs());
    }
    e.used = false; e.id = 0; e.alloc = 0; e.key = 0; e.keyKind = 0xFF; e.arch = 0; e.ftype = -1; e.civRole = 0; e.hireRole = 0; e.annSpot = false; e.dropAtUs = 0; e.haveDesc = false; e.ent = nullptr;
    e.handle = e.svc = 0; e.lastSeenUs = e.lastRxUs = e.createdUs = 0; e.loaded = false; e.pairedBy = 0;
    e.role = own::Role::Unowned; e.haveSnap = false; e.reportedHp = 0xFFFF; e.buf.Clear(); e.haveRx = false; e.deckBuf.Clear(); e.deckRef = deck::Ref{}; e.deckHidden = false; e.deckShipUs = 0; e.deckOwnKind = 0; e.deckOwnUs = 0; e.jackdawCrew = false;
    e.human.store(nullptr); e.want.store(0); e.life.store(0); e.lost.store(0); e.taken = false; e.lastAlias = 0;
    e.dyingUpdates = 0; e.applies = 0; e.noBodyUs = 0; e.unloadAtUs = 0; e.lastBodyHostUs = 0;
    e.engagedUs = 0; e.engagedBy = 0; e.seedPending = false; e.guardFocus.store(nullptr); e.fightSeed.store(0); e.seedResult.store(0);
    e.fmStarted = false; e.fmStartOk.store(0); e.engagedNow.store(0); e.deadPathUpdates = 0; e.unstickTries = 0; e.unstickDone.store(0);
    e.stimDue.store(0); e.reactWait = 0; e.trackUntilUs = 0; e.playedAlias.store(0); e.keepMiss = 0; e.keepFails = 0; e.keepAsked = false;
    e.detectUs = 0; e.sightN = e.sightOurs = e.sightSees = 0; e.sightLogUs = 0; e.aware = sdk::ai::Aware{}; e.haveAware = false;
    if (e.pairFight) avatar::SetPuppetFight(e.pairPeer, false);
    e.pair.store(0); e.pairP = sdk::combat::assassin::Params{}; e.pairPeer = 0; e.pairUs = 0; e.pairAnswer.store(0); e.pairLogged = false;
    e.pairBody.store(nullptr); e.pairNoPuppet.store(0); e.pairKillerStep.store(-1); e.pairKillerType.store(0); e.pairFight = false;
}

bool OthersGuardFwd(const Entry& e);
void Attach(Entry& e, const sdk::ai::Guard& g, uint8_t pairedBy) {
    if (const uintptr_t ac = e.holdAc.exchange(0)) sdk::ai::UnholdAc(ac);   // ReplicaDieHold: a new body is not that corpse
    e.ent = g.ent; e.handle = sdk::entity::HandleOf(g.ent); e.svc = sdk::ai::HealthService(g.ent);
    e.taken = false; e.lastAlias = 0; e.applies = 0; e.dyingUpdates = 0; e.lost.store(0); e.pairedBy = pairedBy;
    e.gen = tick::WorldGen();
    e.snap = g; e.haveSnap = true; e.lastSeenUs = g_lastScanUs;
    e.want.store(e.role == own::Role::Replica ? 1 : 2, std::memory_order_release);
    e.human.store(sdk::entity::HumanOf(g.ent), std::memory_order_release);
    sdk::coop::Adopt(e.human.load(std::memory_order_relaxed));   // [Coop] CoopClasses (Human or AnimalActor)
    e.unloadAtUs = 0; e.lastBodyHostUs = net::HostNowUs();
    if (!e.loaded) { e.loaded = true; g_tablePtr->Loaded(e.id); }
    if (Cfg().fighterType && e.ftype >= 2 && OthersGuardFwd(e)) {   // the S-ftype oracle: a body here of its owner's type
        const int ft = sdk::entity::FighterType(g.ent);
        if (ft >= 2) {
            if (ft == e.ftype) ++s_typeMatch; else ++s_typeMismatch;
            if (ft != e.ftype && s_typeLines < 300) { ++s_typeLines; LOGI("[Own] type mismatch %08X: owner's type %d, body %p here type %d (paired by %u)\n", e.id, e.ftype, g.ent, ft, pairedBy); }
        }
    }
}

// A body the engine freed is often replaced by a new one of the same guard within a moment (S-handover runs 2-8: every
// body loss was "freed (scan)", and each one handed the guard to the other machine at once, then back). So a freed body
// keeps its NetId loaded for kUnloadGraceUs: a replacement pairs (remote NetIds) or re-attaches (ours) without any hand-over;
// only after the grace does the table hear "unloaded". A reload, a merge or a removal unloads at once.
constexpr uint64_t kUnloadGraceUs = 2000000;
uint32_t s_detachLog = 0, s_reattached = 0, s_graceUnloads = 0;
void Detach(Entry& e, const char* why, bool now = true) {   // the body is gone here: no engine call on it
    if (s_detachLog < 300) {
        ++s_detachLog;
        LOGI("[Own] detach %08X (%s): role %s, body %p, last seen %llu ms ago\n", e.id, why,
             e.role == own::Role::Owner ? "owner" : e.role == own::Role::Replica ? "replica" : "unowned", e.ent,
             (unsigned long long)((g_lastScanUs - e.lastSeenUs) / 1000));
    }
    e.human.store(nullptr, std::memory_order_release);
    e.ent = nullptr; e.handle = 0; e.svc = 0; e.taken = false; e.haveSnap = false; e.lost.store(0);
    if (!e.loaded) return;
    if (!now) { e.unloadAtUs = g_lastScanUs + kUnloadGraceUs; return; }
    e.loaded = false; e.unloadAtUs = 0; ++s_unloads; g_tablePtr->Unloaded(e.id);
}
void GraceUnloads(uint64_t nowUs) {
    for (Entry& e : g_e)
        if (e.used && !e.ent && e.loaded && e.unloadAtUs && nowUs >= e.unloadAtUs) {
            e.loaded = false; e.unloadAtUs = 0; ++s_unloads; ++s_graceUnloads; g_tablePtr->Unloaded(e.id);
        }
}

class Game final : public own::Game {
public:
    bool Position(own::Key k, own::Vec3& out) override {
        Entry* e = ById((uint32_t)k);
        if (!e || !e->ent || !e->haveSnap) return false;
        out.x = e->snap.pos[0]; out.y = e->snap.pos[1]; out.z = e->snap.pos[2];
        return true;
    }
    bool PlayerPos(uint8_t peer, own::Vec3& out) override {
        float p[3];
        const bool ok = peer == g_self ? avatar::LocalPos(p) : (net::PeerLive(peer) && avatar::PeerPos(peer, p));
        if (ok) { out.x = p[0]; out.y = p[1]; out.z = p[2]; }
        return ok;
    }
    void OnRole(own::Key k, own::Role r, const own::State& s) override {
        Entry* e = ById((uint32_t)k);
        if (!e) return;
        const own::Role before = e->role;
        e->role = r;
        e->roleSinceUs = net::HostNowUs();
        if (r == own::Role::Owner) {
            if (before == own::Role::Replica && e->haveRx && e->taken) {   // where we drove it vs the old owner's last
                const float d = sqrtf(Dist2(e->actual, e->last.pos));
                ++s_steps; if (d > 1.0f) ++s_stepsOver1; if (d > s_stepMax) s_stepMax = d;
            }
            e->want.store(2, std::memory_order_release);
            e->buf.Clear(); e->haveRx = false; e->reportedHp = 0xFFFF;
            // R-own-5: a guard we got because our player fights it picks the fight up natively, from our player
            if (Cfg().ownCombat && e->engagedUs && net::HostNowUs() - e->engagedUs < 3000000) e->seedPending = true;
        } else if (r == own::Role::Replica) {
            e->want.store(1, std::memory_order_release);
            if (Cfg().ownCombat && before == own::Role::Owner) e->trackUntilUs = net::HostNowUs() + kTrackUs;   // handed away: the watcher's side
        }
        if (s.dead && e->life.load() == 0) e->life.store(e->ent && r == own::Role::Replica ? 1 : 3);
        if (before != r && s_edges < 800) {   // a re-attach re-announces the same role: not an edge
            ++s_edges;
            LOGI("[Own] key %016llX %s -> %s epoch %u host %llu us | body %p arch %04X keyKind %u built %d\n", (unsigned long long)k, RoleName(before), RoleName(r),
                 g_tablePtr->EpochOf(k), (unsigned long long)net::HostNowUs(), e->ent, e->arch, e->keyKind, e->ent && IsBuilt(e->ent) ? 1 : 0);
        }
    }
    void OnTransfer(own::Key k, uint8_t to, int why) override {
        static const char* kWhy[7] = { "claim while not loaded here", "engagement claim", "distance claim", "unloaded here", "owner gone",
                                       "given by its owner", "near claim" };
        if (s_edges < 800) { ++s_edges; LOGI("[Own] transfer %08X -> peer %u (%s) host %llu us\n", (uint32_t)k, to, why >= 0 && why < 7 ? kWhy[why] : "?",
                                             (unsigned long long)net::HostNowUs()); }
    }
    // R-own-4 latch: our player fought it within kLatchUs (our hit, our focus, its focus on us), or (OwnNear, 3D) its
    // detection started on our player within kLatchUs: every claim is refused while it holds.
    bool KeepOwner(own::Key k) override {   // [Coop] CrewKeep: a player's Jackdaw crew stays with its owner (who forgets it)
        const Entry* e = ById((uint32_t)k);
        if (e && e->civRole && CivOn()) { ++s_civHeld; return true; }   // [Coop] CivilianRelay: the host's for good
        if (!Cfg().crewKeep || !e || !e->jackdawCrew) return false;
        ++s_keepHeld;
        return true;
    }
    bool HoldEngaged(own::Key k) override {
        Entry* e = ById((uint32_t)k);
        if (!e) return false;
        if (Cfg().hiredSync && e->hireRole && e->ent && !Home(e->ent, kHomeM)) { ++s_hireHeld; return true; }   // with our player, away from its spot
        const uint64_t now = net::HostNowUs();
        if (Cfg().ownCombat && e->engagedUs && now - e->engagedUs < kLatchUs) return true;
        // [Coop] CrewDeck (S-crewdeck run 3): a near claim gave the host's Jackdaw crew to the guest, whose new body of it
        // stood on the guest's own Jackdaw (60 % of the K1 misses). A body on a player's Jackdaw stays with its owner.
        if (Cfg().crewDeck && e->deckOwnKind == deck::kJackdaw && now - e->deckOwnUs < 1000000) { ++s_deckClaimHeld; return true; }
        return Cfg().ownNear && e->detectUs && now - e->detectUs < kLatchUs;
    }
    int32_t ApplyDamage(own::Key k, int32_t amount, own::Key) override {
        Entry* e = ById((uint32_t)k);
        if (!e || !e->ent || !e->svc) return 0;
        const int cur = sdk::ai::Life(e->svc);
        if (cur < 0) return -1;
        if (e->pair.load() == 3) {   // AssassinPair: its paired death runs natively here; the killer's copy's hit is that death
            if (s_killLines < kKillLineCap) {
                ++s_killLines;
                LOGI("[Own] damage request on %08X ignored: its assassination pair runs here (amount %d, life %d) host %llu us\n",
                     (uint32_t)k, amount, cur, (unsigned long long)net::HostNowUs());
            }
            return cur;
        }
        const int next = cur - amount;
        if (s_killLines < kKillLineCap) {   // S-kills-own: a damage request applied by its owner (us)
            ++s_killLines;
            LOGI("[Own] damage applied to %08X: amount %d, life %d -> %d%s, body %p host %llu us\n", (uint32_t)k, amount, cur, next > 0 ? next : 0,
                 next <= 0 ? " (kill)" : "", e->ent, (unsigned long long)net::HostNowUs());
        }
        if (next <= 0) {   // a request cannot wait for the next frame: retry the gate up to 2 ms (coordgate.h)
            sdk::combat::coordgate::Section g(2000);
            sdk::ai::Kill(e->ent, true);
            return 0;
        }
        sdk::ai::SetLifeOwned(e->svc, next);
        return next;
    }
    void ShowLife(own::Key k, int32_t life) override {
        Entry* e = ById((uint32_t)k);
        if (!e || !e->svc || life <= 0 || e->life.load() != 0) return;
        if (sdk::ai::Life(e->svc) != life) { sdk::ai::SetLifeOwned(e->svc, life); ++s_shown; }
    }
    void OnDeath(own::Key k) override {
        // A replica's body is killed by its own update; the owner's already died in its own engine (killing a dead body
        // again is the crash AU-RW's health.md H4 warns about), so it only becomes a corpse here.
        Entry* e = ById((uint32_t)k);
        if (e && s_killLines < kKillLineCap) {
            ++s_killLines;
            LOGI("[Own] death of %08X known here: role %s, body %s, life state %d host %llu us\n", (uint32_t)k, RoleName(e->role),
                 e->ent ? "yes" : "no", e->life.load(), (unsigned long long)net::HostNowUs());
        }
        if (e && e->life.load() == 0) e->life.store(e->ent && e->role == own::Role::Replica ? 1 : 3, std::memory_order_release);
    }
};

class Out final : public own::Out {
public:
    bool Post(uint8_t peer, const net::Event& e) override { return net::PostEvent(peer, e); }
};

Game       g_game;
Out        g_out;
own::Table g_table(g_game, g_out);

// ---- announce ------------------------------------------------------------------------------------------------------
// kGuardSpawned in this mode: arch u16 | pos f32x3 | key u64 | kind u8 | ftype i8 | hire u8 (older builds: no ftype / hire; hire = role 4 / 5,
// | 0x80 when pos is its group spot) (netId = the NetId, its allocator in the top byte)
void Announce(uint8_t peer, const Entry& e) {
    net::Event ev; ev.type = wire::kGuardSpawned; ev.netId = e.id;
    net::Writer w(ev.data, sizeof(ev.data));
    w.U16(e.arch); for (int k = 0; k < 3; ++k) w.F32(e.annPos[k]); w.U64(e.key); w.U8(e.keyKind); w.U8((uint8_t)e.ftype); w.U8((uint8_t)(e.hireRole | (e.annSpot ? 0x80 : 0)));
    w.U8(civ::AnnounceByte(e.civRole));   // [Coop] CivilianRelay (byte 26; older builds stop at 25)
    ev.len = (uint8_t)w.size();
    if (net::PostEvent(peer, ev)) ++s_annTx;
}

// A claimed pair (5) ends 3 or 4 only if nobody moved it meanwhile: a Reset (0) or our own kill (3) wins over the claim
// (review 2026-12-05, second pass).
void PairDone(Entry& e, int to) { int c = 5; e.pair.compare_exchange_strong(c, to, std::memory_order_acq_rel); }

void OnSpawned(const net::InEvent& in) {
    const uint32_t id = in.ev.netId;
    if (!id || net::OwnerOf(id) != in.peer) return;   // a machine announces only its own NetIds
    net::Reader rd(in.ev.data, in.ev.len);
    const uint16_t arch = rd.U16(); float pos[3]; for (float& f : pos) f = rd.F32();
    const uint64_t key = rd.U64(); const uint8_t kind = rd.U8();
    const int8_t ftype = in.ev.len >= 24 ? (int8_t)rd.U8() : (int8_t)-1;
    const uint8_t hire = in.ev.len >= 25 ? rd.U8() : 0;
    const uint8_t civRole = civ::ParseAnnounceByte(in.ev.len, in.ev.len >= 26 ? rd.U8() : (uint8_t)0);
    if (!rd.ok()) return;
    Entry* e = ById(id);
    if (!e) { e = NewEntry(); if (!e) return; Reset(*e); e->used = true; e->id = id; e->alloc = in.peer; e->createdUs = net::HostNowUs(); }
    e->arch = arch; memcpy(e->annPos, pos, sizeof(pos)); e->key = key; e->keyKind = kind; e->ftype = ftype; e->hireRole = hire & 0x7F; e->annSpot = (hire & 0x80) != 0; e->civRole = civRole; e->haveDesc = true;
    ++s_annRx;
}

void OnRemoved(const net::InEvent& in) {
    Entry* e = ById(in.ev.netId);
    if (!e || net::OwnerOf(in.ev.netId) != in.peer) return;
    if (((Cfg().hiredSync && e->hireRole) || e->civRole) && e->ent && e->taken) {   // back at its spot there (CivilianRelay: left the area): our body goes back to its AI first
        e->want.store(2, std::memory_order_release);
        e->dropAtUs = g_lastScanUs + kDropUs;
        return;
    }
    if (e->ent) Detach(*e, "removed by its announcer");
    e->want.store(2);
    Reset(*e);
}

// ---- the life hook (any thread): a SetLife on a live replica body becomes a request to the owner ----------------------
struct SvcMap { uint32_t svc[kMax]; uint32_t id[kMax]; uint8_t pass[kMax]; int n; };   // pass: AssassinPair 3, the write goes through
DoubleBuf<SvcMap> g_svcMap;
struct DamageCmd { uint32_t id; int32_t amount; };
void Engaged(Entry& e, uint8_t by);   // below
void ApplyDamageCmd(const void* args) {
    DamageCmd d; memcpy(&d, args, sizeof(d)); ++s_dmgReq;
    // R-own-4: a hit on a replica within 8 m of our player is our player's (pistol range aside: a shot also focuses)
    if (Cfg().ownCombat) {
        Entry* e = ById(d.id);
        float me[3];
        if (e && e->ent && e->haveSnap && avatar::LocalPos(me) && Dist2(e->snap.pos, me) <= 64.0f) Engaged(*e, 1);
    }
    if (s_killLines < kKillLineCap) {   // S-kills-own: a hit on a replica body, blocked here, as a request to its owner
        Entry* e = ById(d.id);
        ++s_killLines;
        LOGI("[Own] hit on replica %08X: amount %d to owner peer %u, body %p host %llu us\n", d.id, d.amount, (unsigned)g_table.OwnerOf(d.id),
             e ? e->ent : nullptr, (unsigned long long)net::HostNowUs());
    }
    g_table.LocalHit(d.id, d.amount, 0);
}
bool LifeFilter(uint32_t svc, int newLife) {
    uint32_t id = 0; bool pass = false;
    { DoubleBuf<SvcMap>::Reader m(g_svcMap); for (int i = 0; i < m->n; ++i) if (m->svc[i] == svc) { id = m->id[i]; pass = m->pass[i] != 0; break; } }
    if (!id) return false;
    const int cur = sdk::ai::Life(svc);
    if (cur < 0 || newLife >= cur) return false;
    const DamageCmd cmd{ id, cur - (newLife < 0 ? 0 : newLife) };
    if (!tick::Post(&ApplyDamageCmd, &cmd, sizeof(cmd))) s_postDropped.fetch_add(1);
    if (pass) return false;   // AssassinPair: our player's native paired kill of this replica ends in its own death here
    s_blocked.fetch_add(1);
    return true;
}
void PublishSvcMap() {
    SvcMap& m = g_svcMap.BeginWrite();
    m.n = 0;
    for (const Entry& e : g_e)
        if (e.used && e.ent && e.svc && e.role == own::Role::Replica && e.life.load() == 0 && m.n < kMax) {
            // S-assassin run 5: a replayed pair's own paired death (SetLife) was blocked here and its body stood at hp 36 in
            // stage 9 for good; both a local and a replayed pair end in the engine's own death on this body
            m.svc[m.n] = e.svc; m.id[m.n] = e.id; m.pass[m.n] = e.pair.load() == 3 ? 1 : 0; ++m.n;
        }
    g_svcMap.Publish();
}

// ---- session, world, scan, pairing ---------------------------------------------------------------------------------
void CheckGen() {
    const uint32_t gen = tick::WorldGen();
    if (gen == g_gen) return;
    const bool first = g_gen == 0;
    g_gen = gen;
    if (first) return;
    int n = 0;
    for (Entry& e : g_e) if (e.used && e.ent) { Detach(e, "world reload"); ++n; }
    g_nLoose = 0;
    g_civHiddenN = 0;   // CivilianRelay: the reload freed them
    ++s_reloads;
    LOGW("[Own] the world was reloaded (gen %u): %d bodies forgotten; their NetIds go to the other player (R-own-7)\n", gen, n);
}

void Peers() {
    const uint8_t self = net::SelfId();
    if (self != g_self) {
        g_self = self;
        g_table.Reset(self);
        for (bool& u : g_up) u = false;
        for (Entry& e : g_e) if (e.used) { if (e.ent) e.want.store(2); Reset(e); }
        g_nLoose = 0;
        if (self == own::kNone) return;
        LOGI("[Own] session self=%u: the table starts empty\n", self);
    }
    if (self == own::kNone) return;
    for (uint8_t p = 0; p < net::kMaxPeers; ++p) {
        if (p == self) continue;
        const bool live = net::PeerLive(p);
        if (live && !g_up[p]) {
            g_up[p] = true; g_table.PeerUp(p);
            for (const Entry& e : g_e) if (e.used && e.alloc == self && e.haveDesc) Announce(p, e);   // join resync of our NetIds
            // OwnJoinResync: what p sent before our session started was dropped (the table above was reset, and
            // Table::OnEvent refuses events while self is none): ask p for its join resync again
            if (Cfg().ownJoinResync) {
                net::Event ev; ev.type = wire::kOwnHello; ev.netId = 0; ev.len = 0;
                if (net::PostEvent(p, ev)) ++s_helloTx;
            }
            LOGI("[Own] peer %u up\n", p);
        } else if (!live && g_up[p]) { g_up[p] = false; g_table.PeerDown(p); LOGI("[Own] peer %u down\n", p); }
    }
}

void Scan(uint64_t nowUs) {
    float centers[1 + net::kMaxPeers][3]; int nc = 0;
    if (avatar::LocalPos(centers[nc])) ++nc;
    g_nRemote = 0;
    for (uint8_t p = 0; p < net::kMaxPeers; ++p) if (p != g_self && net::PeerLive(p) && avatar::PeerPos(p, centers[nc])) { memcpy(g_remote[g_nRemote++], centers[nc], sizeof(g_remote[0])); ++nc; }
    if (Cfg().hiredSync) RefreshSpots(nowUs);
    g_nScan = nc ? sdk::ai::Scan(centers, nc, (float)Cfg().syncRadiusM, true, g_scan, kMax, Cfg().hiredSync != 0) : 0;
    if (CivOn() && nc && g_nScan < kMax) {   // [Coop] CivilianRelay: civilians after the fighters, so a crowd never crowds out a guard
        static sdk::ai::Guard s_civScan[kMax];
        const int n = sdk::ai::Scan(centers, nc, (float)Cfg().civRadiusM + kCivShowMarginM, true, s_civScan, kMax, false, Cfg().civilianRelay != 0, Cfg().animalRelay != 0);
        for (int i = 0; i < n && g_nScan < kMax; ++i) if (Relayed(s_civScan[i].role)) g_scan[g_nScan++] = s_civScan[i];
    }
    if (Cfg().crewKeep) {   // [Coop] CrewKeep: a built body no replica holds is not ours to see
        PruneQuar();
        int n = 0;
        for (int i = 0; i < g_nScan; ++i) {
            void* ent = g_scan[i].ent;
            if (IsQuar(ent) || (!ByEnt(ent) && IsBuilt(ent))) { Quarantine(ent); ++s_quarSkipped; continue; }
            g_scan[n++] = g_scan[i];
        }
        g_nScan = n;
    }
    // loose list: keep those still seen, add the new ones
    Loose keep[kMax]; int nk = 0;
    for (int i = 0; i < g_nScan; ++i) {
        const sdk::ai::Guard& g = g_scan[i];
        if (Entry* e = ByEnt(g.ent)) {
            // S-kills-own: a body's dead flag as this machine's scan reads it (both copies; the judge pairs them by NetId)
            const bool wasDead = e->haveSnap && e->snap.dead != 0;
            if ((g.dead != 0) != wasDead && e->haveSnap && s_killLines < kKillLineCap) {
                ++s_killLines;
                LOGI("[Own] body %08X %s here: role %s, life state %d, body %p, hp %u host %llu us\n", e->id, g.dead ? "dead" : "alive again",
                     RoleName(e->role), e->life.load(), g.ent, (unsigned)g.hp, (unsigned long long)net::HostNowUs());
            }
            e->snap = g; e->haveSnap = true; e->lastSeenUs = nowUs; e->lastBodyHostUs = net::HostNowUs(); if (e->alloc == g_self && !e->annSpot) memcpy(e->annPos, g.pos, sizeof(e->annPos)); continue; }
        uint64_t first = nowUs;
        for (int j = 0; j < g_nLoose; ++j) if (g_loose[j].ent == g.ent) { first = g_loose[j].firstUs; break; }
        if (nk < kMax) keep[nk++] = Loose{ g.ent, first, nowUs };
    }
    memcpy(g_loose, keep, sizeof(Loose) * nk); g_nLoose = nk;
    for (Entry& e : g_e) {
        if (!e.used || !e.ent) continue;
        if (e.lost.load(std::memory_order_acquire)) Detach(e, "freed (own update)", false);
        else if (!sdk::entity::StillIs(e.handle, e.ent)) Detach(e, "freed (scan)", false);
        else if (nowUs - e.lastSeenUs > kUnseenUs) Detach(e, "unseen 10 s");
    }
    if (Cfg().hiredSync) {   // ours, back at its spot or left behind: nobody's again
        // Left behind (run 64, 2026-12-06): the guest teleported 165 m away from its four followers; 11 s later the game
        // despawned them, the scan read that as four deaths (EngineIsAlive 0x0133F550 false, hp 65535) and the host played
        // four death copies. A follower that far from our player is dismissed by the game anyway: release it first.
        float me[3];
        const bool haveMe = avatar::LocalPos(me);
        for (Entry& e : g_e) {
            if (!e.used || !e.ent || !e.hireRole || e.alloc != g_self || e.role != own::Role::Owner || e.life.load() != 0) continue;
            const bool home = Home(e.ent, kHomeM) != nullptr;
            const bool behind = !home && haveMe && e.haveSnap && Dist2(e.snap.pos, me) > kLeashM * kLeashM;
            if (!home && !behind) continue;
            if (s_hireLines < 400) { ++s_hireLines; LOGI("[Hire] %08X (role %u, body %p) %s: removed host %llu us\n", e.id, e.hireRole, e.ent, home ? "back at its spot" : "left behind (over 50 m from our player)", (unsigned long long)net::HostNowUs()); }
            net::Event ev; ev.type = wire::kGuardRemoved; ev.netId = e.id; ev.len = 0; net::PostEvent(net::kAllPeers, ev);
            Detach(e, home ? "back at its spot" : "left behind");
            Reset(e);
            if (home) ++s_hireBack; else ++s_hireBehind;
        }
    }
}

const sdk::ai::Guard* ScanRow(void* ent) { for (int i = 0; i < g_nScan; ++i) if (g_scan[i].ent == ent) return &g_scan[i]; return nullptr; }

// A NetId another machine's guard is: announced by another machine, or (OwnRebody) one of ours that another machine owns
// now. S-kills-own runs 4, 5, 8: the engine freed the host's body of its own 0x1A, the NetId went to the guest ("unloaded
// here"), and the host never paired or built a body for it again (both paths took only other machines' NetIds); its
// respawned bodies got new NetIds 1.8 s later, which the guest built replicas for.
bool OthersGuard(const Entry& e) { return e.alloc != g_self || (Cfg().ownRebody && e.role == own::Role::Replica); }
bool OthersGuardFwd(const Entry& e) { return OthersGuard(e); }

// [Dev] ReplicaWave (DevTools, a joiner only): pair no remote NetId with this engine's bodies and announce none of them,
// so every streamed guard within 40 m needs a replica build here at once: the spawn-gap wave of E4 run 1 (20 replicas
// announced together took 30 s at 1.5 s a build), staged on one PC (S-wave).
bool ReplicaWave() {
#ifdef AC4COOP_DEVTOOLS
    return Cfg().devReplicaWave && g_self != own::kNone && g_self != 0;
#else
    return false;
#endif
}

void Pair(uint64_t nowUs) {
    const bool wave = ReplicaWave();
    static bool s_waveLogged = false;
    if (wave && !s_waveLogged) { s_waveLogged = true; LOGI("[Own] replica wave on ([Dev] ReplicaWave=1): no pairing with our bodies, none announced\n"); }
    // Remote NetIds without a body here: exact key, then near key, then class + position among loose bodies.
    for (int pass = 1; pass <= 2 && !wave; ++pass)
    for (Entry& e : g_e) {
        if (!e.used || e.ent || !OthersGuard(e) || !e.haveDesc || e.life.load() != 0) continue;
        if (pass == 1 && (!e.key || e.civRole)) continue;   // CivilianRelay: crowd keys are random per copy
        const float* at = e.annSpot || !e.haveRx ? e.annPos : e.last.pos;
        int best = -1, bestTier = 9; float bestD = 1e30f;
        for (int j = 0; j < g_nLoose; ++j) {
            const sdk::ai::Guard* g = ScanRow(g_loose[j].ent);
            if (!g || g->dead) continue;
            uint64_t k = 0; uint8_t kind = 0;
            const bool rec = sdk::spawn::keys::Of(g->ent, &k, &kind);
            const float d = Dist2(g->pos, at);
            int tier;
            if (pass == 1) {
                if (!rec || !k || d > kKeyPairM * kKeyPairM) continue;
                tier = k == e.key ? 1 : sdk::spawn::keys::Near(k, e.key) ? 3 : 9;
                if (tier == 9) continue;
            } else {
                if (e.civRole) {   // [Coop] CivilianRelay: one of our civilians, same class first, any civilian after 3 s
                    const int ct = civ::PairTier(e.civRole, e.arch, g->arch, g->role, d, kPosPairM, net::HostNowUs() - e.createdUs >= kCivAnyUs);
                    if (ct == 9) continue;
                    if (ct < bestTier || (ct == bestTier && d < bestD)) { bestTier = ct; bestD = d; best = j; }
                    continue;
                }
                if (Relayed(g->role)) continue;   // a guard NetId never takes a civilian or animal body
                if (e.hireRole) {   // HiredSync: a body of the same kind still at that spot here
                    if (g->role != e.hireRole || d > kPosPairM * kPosPairM) continue;
                    const sdk::combat::coord::Member* sp = Home(g->ent, kAwayM);
                    if (!sp || (e.annSpot && Dist2(sp->spot, e.annPos) > 9.0f)) continue;
                } else if (g->arch != e.arch || d > kPosPairM * kPosPairM) continue;
                bool otherType = false;
                if (Cfg().fighterType && e.ftype >= 2) {   // bug 4: the class tag is shared by soldier types (0x35F7)
                    const int ft = sdk::entity::FighterType(g->ent);
                    if (ft >= 2 && ft != e.ftype) {
                        // FighterTypeFallback (two-machine run 2: missing40=6, ftype rej 20): after 4 s near us with no body,
                        // a body of another type (tier 4: any body of its own type still wins)
                        if (!(Cfg().fighterTypeFallback && e.noBodyUs && net::HostNowUs() - e.noBodyUs >= 4000000)) { ++s_typeRej; continue; }
                        otherType = true;
                    }
                }
                if (rec && k) {   // reserved for the NetId whose key it is
                    bool claimed = false;
                    for (const Entry& o : g_e)
                        if (&o != &e && o.used && !o.ent && OthersGuard(o) && o.key && (o.key == k || sdk::spawn::keys::Near(o.key, k))) { claimed = true; break; }
                    if (claimed) continue;
                }
                tier = otherType ? 4 : 2;
            }
            if (tier < bestTier || (tier == bestTier && d < bestD)) { bestTier = tier; bestD = d; best = j; }
        }
        if (best < 0) { if (pass == 2) ++s_pairFail; continue; }
        const sdk::ai::Guard* g = ScanRow(g_loose[best].ent);
        if (e.civRole) {   // CivilianRelay: a hidden body of ours is shown as it becomes the host's civilian
            CivShow(g->ent);
            if (bestTier == 4) ++s_civPairAny; else ++s_civPairSame;
            if (s_civLines < 400) { ++s_civLines; LOGI("[Civ] %08X (role %u, class %04X) paired: body %p here (role %u, class %04X), %s, %.1f m host %llu us\n", e.id, e.civRole, e.arch, g->ent, g->role, g->arch, bestTier == 4 ? "any civilian" : "same class", sqrtf(bestD), (unsigned long long)net::HostNowUs()); }
            bestTier = 2;
        }
        if (bestTier == 4) { ++s_typeFbPair; bestTier = 2; }   // FighterTypeFallback: a class + position pair
        Attach(e, *g, (uint8_t)bestTier);
        if (e.hireRole) {
            ++s_hirePaired;
            if (s_hireLines < 400) { ++s_hireLines; LOGI("[Hire] %08X (role %u, peer %u's) paired: body %p here, tier %d, %.1f m from %s host %llu us\n", e.id, e.hireRole, e.alloc, g->ent, bestTier, sqrtf(bestD), e.annSpot ? "its spot" : "its stream", (unsigned long long)net::HostNowUs()); }
        }
        if (bestTier == 1) ++s_pairExact; else if (bestTier == 3) ++s_pairNear; else ++s_pairPos;
        if (e.alloc == g_self) {   // OwnRebody
            ++s_rebodyPaired;
            if (s_edges < 800) { ++s_edges; LOGI("[Own] rebody %08X: paired (tier %d, %.1f m from its owner's stream) body %p host %llu us\n", e.id, bestTier, sqrtf(bestD), g->ent, (unsigned long long)net::HostNowUs()); }
        }
        g_loose[best] = g_loose[--g_nLoose];
    }
    // Duplicates (S-handover run 1: the guest gave its own NetId to bodies that were host guards announced a moment
    // later, so one guard had an owner on each machine): a lower peer's NetId still unpaired here takes the body of one
    // of OUR NetIds if that body fits it (its key exactly or one cell away, or the same class within kAbsorbM). Our NetId is
    // retired (kGuardRemoved); only the higher peer id gives way, so the two machines never both retire.
    for (Entry& e : g_e) {
        if (!e.used || e.ent || e.alloc == g_self || e.alloc > g_self || !e.haveDesc || e.life.load() != 0 || e.civRole) continue;
        const float* at = e.haveRx ? e.last.pos : e.annPos;
        Entry* best = nullptr; int bestTier = 9; float bestD = 1e30f;
        for (Entry& m : g_e) {
            if (!m.used || !m.ent || m.alloc != g_self || !m.haveSnap || m.life.load() != 0 || m.civRole) continue;
            uint64_t k = 0; uint8_t kind = 0;
            const bool rec = sdk::spawn::keys::Of(m.ent, &k, &kind);
            const float d = Dist2(m.snap.pos, at);
            int tier = 9;
            if (rec && k && e.key && d <= kKeyPairM * kKeyPairM) tier = k == e.key ? 1 : sdk::spawn::keys::Near(k, e.key) ? 3 : 9;
            if (tier == 9 && m.snap.arch == e.arch && d <= kAbsorbM * kAbsorbM) tier = 2;
            if (tier == 2 && Cfg().fighterType && e.ftype >= 2) {
                const int ft = sdk::entity::FighterType(m.ent);
                if (ft >= 2 && ft != e.ftype) { ++s_typeRej; tier = 9; }
            }
            if (tier == 9) continue;
            if (tier < bestTier || (tier == bestTier && d < bestD)) { bestTier = tier; bestD = d; best = &m; }
        }
        if (!best) continue;
        const sdk::ai::Guard g = best->snap;
        const uint32_t retired = best->id;
        Detach(*best, "merged into a lower peer's NetId");
        net::Event ev; ev.type = wire::kGuardRemoved; ev.netId = retired; ev.len = 0; net::PostEvent(net::kAllPeers, ev);
        Reset(*best);
        Attach(e, g, (uint8_t)bestTier);
        ++s_merged;
        if (s_edges < 800) { ++s_edges; LOGI("[Own] merge: our %08X gives its body to %08X (tier %d, %.1f m)\n", retired, e.id, bestTier, sqrtf(bestD)); }
    }
    // Loose bodies past the grace: our own NetId, announced.
    // A higher peer waits longer next to a lower peer's player (S-handover run 7: the guest's quick NetIds for bodies that
    // were the host's guards merged a moment later, and the host's replica builds for them were orphaned, 15 of 18).
    // N players (n-players.md s3): every lower peer counts, not only the first one with a position (two players: peer 0).
    float lowPlayers[net::kMaxPeers][3]; int nLow = 0;
    for (uint8_t p = 0; p < g_self && p < net::kMaxPeers; ++p) if (net::PeerLive(p) && avatar::PeerPos(p, lowPlayers[nLow])) ++nLow;
    auto nearLow = [&](const float* at) { for (int i = 0; i < nLow; ++i) if (Dist2(at, lowPlayers[i]) <= 3600.0f) return true; return false; };
    float myPos[3];
    const bool haveMyPos = avatar::LocalPos(myPos);   // HiredSync: a follower past kLeashM is not ours to claim (run 65: re-claimed every 4 s)
    int civAllocThisPass = 0;
    for (int j = 0; j < g_nLoose && !wave;) {
        const sdk::ai::Guard* g = ScanRow(g_loose[j].ent);
        if (g && !g->dead) {   // a replacement for one of our NetIds whose body was just freed (same class within 12 m)
            Entry* best = nullptr; float bestD = 12.0f * 12.0f;
            for (Entry& m : g_e) {
                if (!m.used || m.ent || m.alloc != g_self || !m.loaded || !m.unloadAtUs || m.arch != g->arch || m.life.load() != 0) continue;
                const float d = Dist2(m.annPos, g->pos);
                if (d <= bestD) { bestD = d; best = &m; }
            }
            if (best) { Attach(*best, *g, 0); memcpy(best->annPos, g->pos, sizeof(best->annPos)); ++s_reattached; g_loose[j] = g_loose[--g_nLoose]; continue; }
        }
        if (Cfg().hiredSync && g && IsHireRole(g->role) && (Home(g->ent, kAwayM) || ReleasedAway(g->ent) || (haveMyPos && Dist2(g->pos, myPos) > kLeashM * kLeashM))) { ++j; continue; }   // at its spot: each copy's own
        uint8_t civRole = 0;
        if (g && Relayed(g->role)) {   // [Coop] CivilianRelay: only the host names civilians, near a remote player
            if (g_self != 0 || !civ::HostAllocates(g->pos, g_remote, g_nRemote, (float)Cfg().civRadiusM, CivCount(), Cfg().civMax)) { ++j; continue; }
            if (civAllocThisPass >= kCivAllocPerPass) { ++s_civAllocBurst; ++j; continue; }   // next pass
            civRole = g->role;
        }
        const uint64_t grace = g_self == 0 ? kGraceHostUs : (g && nearLow(g->pos)) ? kGraceNearLowUs : kGraceUs;
        if (!g || g->dead || nowUs - g_loose[j].firstUs < grace) { ++j; continue; }
        Entry* e = NewEntry();
        if (!e) break;
        Reset(*e);
        e->used = true; e->id = net::MakeNetId(g_self, ++g_counter); e->alloc = g_self; e->createdUs = net::HostNowUs();
        uint8_t kind = 0xFF; uint64_t k = 0;
        if (sdk::spawn::keys::Of(g->ent, &k, &kind)) { e->key = k; e->keyKind = kind; }
        e->arch = g->arch; memcpy(e->annPos, g->pos, sizeof(e->annPos)); e->haveDesc = true;
        e->ftype = Cfg().fighterType ? (int8_t)sdk::entity::FighterType(g->ent) : (int8_t)-1;
        e->civRole = civRole;
        if (civRole) {
            ++s_civAlloc; ++civAllocThisPass;
            if (s_civLines < 400) { ++s_civLines; LOGI("[Civ] ours %08X: role %u class %04X body %p at (%.1f, %.1f, %.1f) host %llu us\n", e->id, civRole, g->arch, g->ent, g->pos[0], g->pos[1], g->pos[2], (unsigned long long)net::HostNowUs()); }
        }
        if (Cfg().hiredSync && IsHireRole(g->role)) {
            e->hireRole = g->role;
            if (const HireMemo* m = MemoOf(g->ent)) { if (m->arch) e->arch = m->arch; memcpy(e->annPos, m->spot, sizeof(e->annPos)); e->annSpot = true; }
            ++s_hireAlloc;
            if (s_hireLines < 400) { ++s_hireLines; LOGI("[Hire] ours %08X: role %u body %p left its spot%s (%.1f, %.1f, %.1f), tag %04X, type %d, at (%.1f, %.1f, %.1f) host %llu us\n", e->id, e->hireRole, g->ent, e->annSpot ? "" : " (spot unknown)", e->annPos[0], e->annPos[1], e->annPos[2], e->arch, e->ftype, g->pos[0], g->pos[1], g->pos[2], (unsigned long long)net::HostNowUs()); }
        }
        Attach(*e, *g, 0);
        Announce(net::kAllPeers, *e);
        ++s_alloc;
        g_loose[j] = g_loose[--g_nLoose];
    }
    // Replica spawn ([Coop] ReplicaSpawn, coop-model.md 3A): a remote guard streaming within 40 m of our player that has
    // had no body here for 3 s (nothing to pair: this engine did not spawn it) gets one built from one of our own specs
    // of its class. The build is attached in AttachBuilt; the drive moves it onto the owner's guard.
    if (Cfg().replicaSpawn && sdk::spawn::Installed()) {
        float me[3];
        const bool haveMe = avatar::LocalPos(me);
        const uint64_t hostNow = net::HostNowUs();
        for (Entry& e : g_e) {
            const bool want = haveMe && e.used && !e.ent && !e.civRole && OthersGuard(e) && e.haveDesc && e.haveRx && !e.last.dead &&
                              e.life.load() == 0 && hostNow - e.lastRxUs < 1000000 && Dist2(e.last.pos, me) <= 1600.0f;
            if (!want) { e.noBodyUs = 0; continue; }
            if (!e.noBodyUs) { e.noBodyUs = hostNow; continue; }
            if (hostNow - e.noBodyUs < 2000000 || hostNow - e.createdUs < 4000000 || sdk::spawn::Pending(e.id)) continue;   // young NetIds may merge (run 11: 3 s + 6 s left 2 missing at a 20 s mark)
            if (sdk::spawn::Want(e.arch, e.key, e.id, Cfg().fighterType ? e.ftype : (int8_t)-1)) ++s_spawnWants;
        }
    }
    // Forget entries with no body here and no stream for a while (the guard left every machine's range).
    // Our own NetIds go after 5 s with no body anywhere (no body here, no stream from the other machine): S-handover run 5
    // had 22 such ghosts on the host at mark D, owned by nobody's body and counted as missing guards on the guest.
    for (Entry& e : g_e) {
        if (!e.used || e.ent) continue;
        if (e.loaded && e.unloadAtUs) continue;   // a freed body's grace: a replacement may still re-attach
        uint64_t lastHost = e.lastRxUs > e.createdUs ? e.lastRxUs : e.createdUs;
        if (e.lastBodyHostUs > lastHost) lastHost = e.lastBodyHostUs;   // ours: when it last had a body here
        const uint64_t limit = e.alloc == g_self ? kGhostUs : kForgetUs;
        if (net::HostNowUs() - lastHost > limit) {
            if (e.alloc == g_self) { net::Event ev; ev.type = wire::kGuardRemoved; ev.netId = e.id; ev.len = 0; net::PostEvent(net::kAllPeers, ev); }
            Reset(e); ++s_forgot;
        }
    }
}

void Stream() {   // owner: every owned body seen by this scan
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    size_t off = net::BeginState(w, net::HostNowUs());
    uint8_t cnt = 0;
    for (Entry& e : g_e) {
        if (!e.used || !e.ent || !e.haveSnap || e.role != own::Role::Owner || e.lastSeenUs != g_lastScanUs) continue;
        if (e.civRole) {   // [Coop] CivilianRelay: 10 / 2.5 / 1 Hz by distance to the nearest remote player
            const float d2 = civ::MinDist2(e.snap.pos, g_remote, g_nRemote);
            if (!civ::StreamCivNow(g_scanNo, e.id, d2)) continue;
            ++s_civTx;
            const int per = civ::StreamPeriod(d2);
            if (per == 2) ++s_civTxNear; else if (per == 8) ++s_civTxMid; else ++s_civTxFar;
        }
        net::Record r; r.netId = e.id;
        guardwire::Deck d; deck::Ref ref;
        if (Cfg().crewDeck && deck::FindFor(e.ent, e.snap.pos, e.snap.quat, ref, d.lpos, d.lquat)) {   // [Coop] CrewDeckDrawn: the engine's ship first
            d.kind = ref.kind; d.id = ref.id; ++s_deckTx; e.deckOwnKind = ref.kind; e.deckOwnUs = net::HostNowUs();
            if (ref.kind == deck::kJackdaw) e.jackdawCrew = true;
        }
        guardwire::Encode(e.snap, r, d.kind ? &d : nullptr);
        if (!net::AddRecord(w, r)) {
            net::EndCount(w, off, cnt); net::SendState(body, w.size());
            w = net::Writer(body, sizeof(body)); off = net::BeginState(w, net::HostNowUs()); cnt = 0;
            net::AddRecord(w, r);
        }
        ++cnt; ++s_tx;
        const uint16_t hp = e.snap.dead ? 0 : e.snap.hp;   // R-own-6: the owner's life to every replica, on change
        if (hp != e.reportedHp) { e.reportedHp = hp; g_table.ReportLife(e.id, (int32_t)hp); ++s_reported; }
    }
    if (cnt) { net::EndCount(w, off, cnt); net::SendState(body, w.size()); }
}

void OnGuard(const net::InRecord& r) {
    Entry* e = ById(r.rec.netId);
    if (!e) return;
    if (e->role == own::Role::Owner) { ++s_rxNotReplica; return; }
    if (e->role == own::Role::Replica && r.peer != g_table.OwnerOf(e->id)) { ++s_rxWrongSender; return; }
    guardwire::Rx x;
    if (!guardwire::Decode(r.rec, x)) return;
    e->last = x; e->haveRx = true; e->lastRxUs = net::HostNowUs(); ++s_rx;
    interp::Pose p; memcpy(p.pos, x.pos, sizeof(p.pos)); memcpy(p.quat, x.quat, sizeof(p.quat));
    e->buf.Push((int64_t)r.stampUs, p);
    if (x.deck.kind) {   // [Coop] CrewDeck: on a ship on the owner's copy
        if (x.deck.kind != e->deckRef.kind || x.deck.id != e->deckRef.id) { e->deckBuf.Clear(); e->deckRef.kind = x.deck.kind; e->deckRef.id = x.deck.id; }
        if (x.deck.kind == deck::kJackdaw) e->jackdawCrew = true;
        interp::Pose lp; memcpy(lp.pos, x.deck.lpos, sizeof(lp.pos)); memcpy(lp.quat, x.deck.lquat, sizeof(lp.quat));
        e->deckBuf.Push((int64_t)r.stampUs, lp);
    } else if (e->deckRef.kind) { e->deckBuf.Clear(); e->deckRef = deck::Ref{}; }
}

void OnOwnEvent(const net::InEvent& e) { g_table.OnEvent(e.peer, e.ev); }

// OwnJoinResync: a peer's guard session started (its world loaded after the link came up): it dropped our join resync,
// so it gets it again: our owner grants (Table::PeerUp, idempotent) and our NetIds' announces.
void OnHello(const net::InEvent& in) {
    if (!Cfg().ownJoinResync || g_self == own::kNone || in.peer == g_self || in.peer >= net::kMaxPeers) { ++s_helloDropped; return; }
    ++s_helloRx;
    g_table.PeerUp(in.peer);
    int n = 0;
    for (const Entry& e : g_e) if (e.used && e.alloc == g_self && e.haveDesc) { Announce(in.peer, e); ++n; }
    s_helloResent += (uint32_t)n;
    LOGI("[Own] hello from peer %u: join resync sent again (%d NetIds) host %llu us\n", in.peer, n, (unsigned long long)net::HostNowUs());
}

// [Log] Deck (parity.md K1 / K2): once a second every body of ours or a replica that stands on a ship here, in that
// ship's frame, with host time; tools/deck_judge.py pairs the owner's line with the replica's (delay-matched).
// "off" = a replica whose owner streams it on a ship and which stands on no ship here (or on another one).
uint64_t g_deckCensusUs = 0;
void DeckCensus(uint64_t nowUs) {
    if (nowUs - g_deckCensusUs < 200000) return;   // 5 Hz (v2, 2026-12-10: 1 Hz paired samples up to 0.5 s apart)
    g_deckCensusUs = nowUs;
    const unsigned long long host = (unsigned long long)net::HostNowUs();
    for (const Entry& e : g_e) {
        if (!e.used || !e.ent || !e.haveSnap || e.lastSeenUs != g_lastScanUs) continue;
        if (e.role != own::Role::Owner && e.role != own::Role::Replica) continue;
        deck::Ref ref; float lp[3], lq[4];
        const bool on = deck::Find(e.snap.pos, e.snap.quat, ref, lp, lq);
        if (e.role == own::Role::Replica && e.deckHidden) {
            LOGI("[Deck] %08X replica held want %u %08X (its ship is not here: hidden) host %llu us\n", e.id, e.deckRef.kind, e.deckRef.id, host);
            continue;
        }
        if (e.role == own::Role::Replica && e.deckRef.kind && (!on || ref.kind != e.deckRef.kind || ref.id != e.deckRef.id)) {
            LOGI("[Deck] %08X replica off want %u %08X at %.2f %.2f %.2f host %llu us\n", e.id, e.deckRef.kind, e.deckRef.id, e.snap.pos[0], e.snap.pos[1], e.snap.pos[2], host);
            continue;
        }
        if (!on) continue;
        LOGI("[Deck] %08X %s on %u %08X local %.3f %.3f %.3f host %llu us\n", e.id, e.role == own::Role::Owner ? "owner" : "replica", ref.kind, ref.id, lp[0], lp[1], lp[2], host);
    }
}

void PublishPlans(uint64_t hostNow) {
    const int64_t T = (int64_t)hostNow - (int64_t)Cfg().guardDelayMs * 1000;
    for (Entry& e : g_e) {
        const int lf = e.life.load();
        if (e.deckHidden && e.used && e.ent && (e.role != own::Role::Replica || !Cfg().crewDeck)) {   // no longer a replica
            if (SafeHide(e, 0) || !sdk::entity::StillIs(e.handle, e.ent)) e.deckHidden = false;
        }
        if (!e.used || !e.ent || e.role != own::Role::Replica || (lf != 0 && lf != 6) || e.pair.load() != 0) continue;
        interp::Pose p;
        const interp::How how = e.buf.Sample(T, kExtrapUs, p);
        if ((int)how >= 0 && (int)how < 6) ++s_how[(int)how];   // 3E: how often the replica drive extrapolates
        if (how == interp::How::Empty) continue;
        HookMath::Quaternion q; q.x = p.quat[0]; q.y = p.quat[1]; q.z = p.quat[2]; q.w = p.quat[3];
        HookMath::Transform m; HookMath::ToMatrix(&q, &m);
        m.M41 = p.pos[0]; m.M42 = p.pos[1]; m.M43 = p.pos[2]; m.M44 = 1.0f;
        // [Coop] CrewDeck: on the owner's copy it stands on a ship this copy has too: placed on our hull of that ship
        // where our hull is drawn now (the write recomputes it), always with physics (the controller moves onto the deck)
        void* hull = nullptr; interp::Pose lp;
        if (Cfg().crewDeck && e.deckRef.kind && e.deckBuf.Sample(T, kExtrapUs, lp) != interp::How::Empty && (hull = deck::Resolve(e.deckRef)) != nullptr) {
            HookMath::Transform hm;
            if (deck::ToWorld(hull, lp.pos, lp.quat, hm)) { m = hm; p.pos[0] = hm.M41; p.pos[1] = hm.M42; p.pos[2] = hm.M43; ++s_deckPlans; }
            else hull = nullptr;
        } else if (Cfg().crewDeck && e.deckRef.kind && !deck::Resolve(e.deckRef)) {
            // S-crewdeck arm 1 run 1: after a world reload the replicas were back at once while the partner's Jackdaw
            // ghost waits ~15 s (ShipReplaySettleMs), so its crew stood in the sea. Its ship is not here: hidden and
            // not moved until the ship is (the owner's deck pose is kept in deckBuf meanwhile).
            ++s_deckNoHull;
            if (!e.deckHidden && SafeHide(e, 1)) { e.deckHidden = true; e.deckShipUs = 0; ++s_deckHides; }
            continue;
        }
        // S-crewdeck run 2: a replica shown the moment its ship turned up stood in the sea (z -1.3) for 10-25 s while the
        // placement pulled it back aboard. It stays hidden while placed, and is shown once it stands on that ship's deck
        // here (deck::Find on its scanned pose), or after 10 s
        if (e.deckHidden && hull) {
            const uint64_t nowUs = clock::NowUs();
            if (!e.deckShipUs) e.deckShipUs = nowUs;
            deck::Ref at; float alp[3], alq[4];
            const bool aboard = e.haveSnap && deck::Find(e.snap.pos, e.snap.quat, at, alp, alq) && at.kind == e.deckRef.kind && at.id == e.deckRef.id;
            if ((aboard || nowUs - e.deckShipUs > 10000000) && (SafeHide(e, 0) || !sdk::entity::StillIs(e.handle, e.ent))) {
                e.deckHidden = false; e.deckShipUs = 0; if (!aboard) ++s_deckShowLate;
            }
        } else if (e.deckHidden && (SafeHide(e, 0) || !sdk::entity::StillIs(e.handle, e.ent))) { e.deckHidden = false; e.deckShipUs = 0; }
        bool snap = !e.applies || Dist2(p.pos, e.actual) > kSnapM * kSnapM;
        // ReplicaHold (S-combat-own swap S1): a body that was AI-run until it became a replica crept +x at 0.11 m/s for
        // 35 s (46.4 -> 50.4) while its owner stood still. e.actual is read right after our own write, so it never shows
        // that; the scan's reading does. Off by more than kHoldM: a physics write, which moves the physics body too.
        if (!snap && Cfg().replicaHold && e.haveSnap && Dist2(p.pos, e.snap.pos) > kHoldM * kHoldM) { snap = true; ++s_holdWrites; }
        const uint32_t s = e.plan.seq.load(std::memory_order_relaxed);
        e.plan.seq.store(s + 1, std::memory_order_release);
        std::atomic_thread_fence(std::memory_order_release);
        e.plan.m = m; e.plan.alias = e.last.alias; e.plan.channel = e.last.channel; e.plan.layer = e.last.layer;
        e.plan.ratio = e.last.ratio; e.plan.physics = (snap || hull) ? 1 : 0; e.plan.valid = 1;
        e.plan.deck = hull ? 1 : 0; e.plan.hull = hull;
        if (hull) { memcpy(e.plan.lpos, lp.pos, sizeof(e.plan.lpos)); memcpy(e.plan.lquat, lp.quat, sizeof(e.plan.lquat)); }
        e.plan.seq.store(s + 2, std::memory_order_release);
    }
}

// A guard body's own Human update (the only writer of the body).
// AnimalRelay (2026-12-13, civ-animals2 on 44258b1): animal NetId 00000024 was paired on the guest (same class, 0.0 m)
// but never taken in 1110 census samples, while the AnimalActor update ran (updates=16328). OwnUpdate only runs for an
// entry whose e.human (npc::HumanOf = GetHuman 0x013905A0: AI+0x20 IsKindOf AbstractEntityAI (0x006FCC10), +0x84, +0x24,
// vt[18](0) - 0x10C) is the pointer the update passes; that GetHuman gives the AnimalActor is UNVERIFIED and this run says
// it does not (or gives null). The AnimalActor update sub_1C9B7D0 reaches its entity through *(*(this+0x108)+4) (its
// sub_FA4D30 calls on that +0xC8); Human's own convention is *(this+4) (Human::GetActionComponent 0x005FC110). Each update
// tries both reads, guarded, against the paired animal bodies; a match binds the actor to that entry (one line each).
void AnimalBind(void* actor) {
    if (!actor || !mem::Readable(actor, 0x110)) return;
    const uint32_t a = (uint32_t)(uintptr_t)actor;
    const uint32_t c4 = mem::ReadOr<uint32_t>(a + 4, 0);
    const uint32_t p108 = mem::ReadOr<uint32_t>(a + 0x108, 0);
    const uint32_t c108 = p108 ? mem::ReadOr<uint32_t>(p108 + 4, 0) : 0;
    if (!c4 && !c108) return;
    static std::atomic<int> s_lines{0};
    for (Entry& e : g_e) {
        if (!e.used || !civ::IsAnimalRole(e.civRole) || !e.ent || e.gen != tick::WorldGen() || e.role != own::Role::Replica) continue;
        const uint32_t ent = (uint32_t)(uintptr_t)e.ent;
        if (ent != c4 && ent != c108) continue;
        void* const had = e.human.load(std::memory_order_acquire);
        if (had == actor) return;
        e.human.store(actor, std::memory_order_release);
        sdk::coop::Adopt(actor);   // [Coop] CoopClasses: the actor becomes a CoopAnimal
        if (s_lines.fetch_add(1, std::memory_order_relaxed) < 40)
            LOGI("[Civ] animal %08X actor %p bound to body %p via %s; GetHuman gave %p host %llu us\n", e.id, actor, e.ent,
                 ent == c4 && ent == c108 ? "+4 and +0x108" : ent == c4 ? "+4" : "+0x108+4", had, (unsigned long long)net::HostNowUs());
        return;
    }
}

void OwnUpdate(void* human) {
    if (!human) return;
    for (Entry& e : g_e) {
        if (e.human.load(std::memory_order_acquire) != human) continue;
        if (e.gen != tick::WorldGen()) return;
        e.ownUpdates.fetch_add(1, std::memory_order_relaxed);
        if (!sdk::entity::StillIs(e.handle, e.ent)) { e.human.store(nullptr, std::memory_order_release); e.lost.store(1, std::memory_order_release); return; }
        // AssassinPair (3E): the victim's half of another copy's assassination, on this body, by the killer's puppet here
        const int pr = e.pair.load(std::memory_order_acquire);
        if (pr == 1) {   // a taken body has its behaviour off, and the victim's AI answers the request (0x01ABD8F0)
            if (e.taken) {
                sdk::combat::coordgate::Section g;   // E4 run 1: no behaviour switch while an AI coordinator update runs
                if (!g) return;                 // next update
                sdk::ai::Release(e.ent); e.taken = false;
            }
            int one = 1; e.pair.compare_exchange_strong(one, 2, std::memory_order_acq_rel);   // the tick's timeout may have reset it
            return;
        }
        if (pr == 2) {   // the killer's puppet runs the pair from its own update (PairPuppetHook); alone only without one
            if (!e.pairNoPuppet.load(std::memory_order_acquire)) return;
            int claim = 2;   // the puppet's hook may hold it (it read pairNoPuppet 0 just before the tick set it)
            if (!e.pair.compare_exchange_strong(claim, 5, std::memory_order_acq_rel)) return;
            void* killer = avatar::PuppetEntity(e.pairPeer);
            int32_t ans = 0;
            const int r = killer ? sdk::combat::assassin::Replay(killer, e.ent, e.pairP, ans) : 1;
            e.pairAnswer.store(r == 0 ? 1 : r == 1 ? -1 : (ans ? ans : -4), std::memory_order_release);
            PairDone(e, r == 0 ? 3 : 4);
            return;
        }
        if (pr == 3) {   // the engine plays the pair and the death; the owner's death report only makes it a corpse here
            if (e.life.load(std::memory_order_acquire) == 1) e.life.store(3, std::memory_order_release);
            return;
        }
        if (pr == 4) return;   // the tick logs the refusal and puts the entry back on its normal path
        const int life = e.life.load(std::memory_order_acquire);
        if (life == 1 && Cfg().replicaDie == 2) {
            // E4 run 1 (crash 0x009FF6B0): Kill's death event and Take's behaviour switch reach the guard's AI coordinator's
            // statechart; not while a coordinator update runs on another thread (coordgate.h). Deferred = next update.
            sdk::combat::coordgate::Section g;
            if (!g) return;
            // ReplicaDie=2 (play54: the Dead-context jump of ReplicaDie=1 left the bodies in a T-pose, 5/5 Die calls ok; it skips
            // the engine's dying states and ragdolls at once). The body stays ours (behaviour off: the Ground chart never stands
            // it up), keeps copying its owner's stream, which carries the owner's own death action (play54 host: 0000001E went
            // 8E70D171 -> 27CE2279 at the death report), and holds the last frame (time scale 0) once that action is near its end.
            sdk::ai::Kill(e.ent, false);   // health -1 and the dead flags, collision off, no clip
            if (!e.taken && sdk::ai::Take(e.ent)) e.taken = true;
            e.ctxRc = 0;
            if (Cfg().replicaDieContext) {
                // ReplicaDieContext (2026-12-13, docs/v2/evidence/dead-guards-2026-12-13.md "AI contexts"): the engine's own
                // Ground -> Dead switch (Kamzik's EnterContext / ExitCurrentContext, AC4BFCommunityPatches) into Dead state 2,
                // which requests no action: the Ground chart and its state 115 (the idle re-request) are gone; the owner's
                // relayed death action below is ours and keeps playing.
                int ctxId = -1;   // 2026-12-14: CanDie first (deadctx.h); the main track's context id is logged (rc -2 cases)
                e.ctxRc = sdk::ai::DeadContext(e.ent, &ctxId);
                (e.ctxRc == 1 ? s_ctxEntered : e.ctxRc == 0 ? s_ctxNotDead : s_ctxRefused).fetch_add(1, std::memory_order_relaxed);
                if (s_killLines < kKillLineCap) {
                    ++s_killLines;
                    LOGI("[Own] replica dead context %08X body %p: rc %d (%s) ctx %d host %llu us\n", e.id, e.ent, e.ctxRc, deadctx::Name(e.ctxRc),
                         ctxId, (unsigned long long)net::HostNowUs());
                }
            }
            if (Cfg().replicaDieHold) {
                // ReplicaDieHold (2026-12-13, docs/v2/evidence/dead-guards-2026-12-13.md): Take turns BhvGenericNPC off, but the
                // Human update (sub_16FA7D0) keeps running this body's Ground chart, which re-requests its idle 0x5BE5AA3E
                // (s6: 255-280 replays, the death action never current on 3 of 7). From here every action request the
                // engine makes on this body is refused at the funnel (0x0065DCB0 / 0x0065DC80); ours (the stream copy, the
                // replays) pass. Kept until the entry resets or another body is attached.
                uintptr_t ac = 0;
                const bool held = sdk::ai::HoldDead(e.ent, e.handle, &ac);
                if (held) e.holdAc.store(ac, std::memory_order_release);
                if (s_killLines < kKillLineCap) {
                    ++s_killLines;
                    LOGI("[Own] replica dead hold %08X body %p: %s host %llu us\n", e.id, e.ent, held ? "on" : "refused (no action component / full)",
                         (unsigned long long)net::HostNowUs());
                }
            }
            e.deathFrom = e.lastAlias; e.dieAlias = 0; e.dieClip = false; e.dyingUpdates = 0; e.dieUs = net::HostNowUs();
            e.dieSeen = e.lastAlias; e.dieStableUs = e.dieUs; e.dieMiss = 0; e.dieOwn = 0; e.dieOwnUs = 0; e.dieReplays = 0;
            e.life.store(6, std::memory_order_release);
            s_dieCopy.fetch_add(1, std::memory_order_relaxed);
            uint16_t gp[6] = {};   // dead-guards 2026-12-13: its Ground chart path (s6: the bodies that idled were in 4/26/27, then 115)
            const bool gpOk = sdk::combat::fight::Path(human, gp);
            LOGI("[Own] replica dies as its owner %08X body %p (playing %08X) path %s%u/%u/%u/%u/%u/%u host %llu us\n", e.id, e.ent, e.deathFrom,
                 gpOk ? "" : "?", gp[0], gp[1], gp[2], gp[3], gp[4], gp[5], (unsigned long long)net::HostNowUs());
            return;
        }
        if (life == 6) {
            // play55: 4/4 timeouts on the host. The death action ran, then the body's own state put its idle (5BE5AA3E) over it
            // before 92 %, and the first new streamed alias was sometimes a hit reaction (8E70D168), not the death. Now: the
            // streamed alias must have been stable 0.6 s (the owner's corpse keeps its death action), the body must play it and
            // be past 75 %; if the body's own state takes over meanwhile, the alias is targeted again (it replays and is held).
            const uint64_t now = net::HostNowUs();
            const uint64_t el = now - e.dieUs;
            const uint32_t cur = sdk::drive::CurrentAlias(human);
            const float r = sdk::drive::CurrentRatio(human);
            if (e.lastAlias != e.dieSeen) { e.dieSeen = e.lastAlias; e.dieStableUs = now; }
            // Live 2026-12-12 (krys, host log 9292): 5 of 7 corpses fell back to the clip (one death animation for all) and 2 of
            // those never played it (current stayed the idle 5BE5AA3E, 281 replays, timeout). The alias playing at the death
            // report was already the owner's death action (6C6401F7/F8, 6C640168/16E/224: nothing new followed). With
            // ReplicaDieOwnAction it is used when stable 0.6 s, on the owner's channel, like a newly streamed one.
            const bool ownAtReport = Cfg().replicaDieOwnAction && e.deathFrom != 0;
            if (!e.dieClip && !ownAtReport && e.lastAlias == e.deathFrom && el > 1500000) {   // nothing new streamed: the recorded death clip
                if (sdk::drive::PlayAlias(human, 1818493434u, 0xFFFF, 0, 0.0f)) s_dieClip.fetch_add(1, std::memory_order_relaxed);
                e.dieClip = true; e.dieMiss = 0;
            }
            const uint32_t want = e.dieClip ? 1818493434u : e.lastAlias;
            const bool stable = e.dieClip || now - e.dieStableUs >= 600000;
            // Live 2026-12-12 run 5 (host log 14828, 01000017): the body's own Ground state put its idle back ~60 ms after each
            // replay (273 replays, flapping 6C640162 / 5BE5AA3E), so the death action never reached 75 %. With
            // ReplicaDieOwnAction, after the 3rd replay any sample showing the death action is held at once. Run 6 (host log
            // 12992): starting the replay at 80 % made it worse (4 of 9 timed out on the idle at ratio ~0.8): the ratio lands on
            // the current action, the idle, before the target takes over. Replays start at 0 again.
            const bool late = ownAtReport && e.dieReplays >= 3;
            const bool end = want && stable && cur == want && (r >= 0.75f || late);
            // RD run 1 (2026-12-09, host log 21416, 00000017): the owner's death action 2E694023 never became current; the body sat
            // at the end of its own action 6C6401FA (ratio 1.00, the death action two other replicas held on) and took 104 replays
            // until the 10 s timeout. A body at the end of one other action (ratio >= 0.99, same alias for 1 s; samples showing
            // the wanted alias do not reset it) after >= 10 replays is frozen there as "own", which the judge does not count as
            // held. UNVERIFIED: that a looping idle never reads ratio >= 0.99 for 1 s (play55's idle took over before 92 %).
            if (!e.dieClip && cur && cur != want && cur != e.deathFrom && r >= 0.99f) {
                if (cur != e.dieOwn) { e.dieOwn = cur; e.dieOwnUs = now; }
            } else if (cur != want) e.dieOwn = 0;
            const bool own = !end && e.dieOwn && e.dieReplays >= 10 && now - e.dieOwnUs >= 1000000;
            if (end || own || el > 10000000) {
                e.dieAlias = own ? e.dieOwn : want;
                if (end && late && r < 0.75f) sdk::drive::SetRatio(human, 0.8f);   // caught early in the death action: its fallen end
                sdk::drive::Freeze(human);
                if (end) s_dieFrozen.fetch_add(1, std::memory_order_relaxed); else s_dieTimeout.fetch_add(1, std::memory_order_relaxed);   // own counts as a timeout
                uint32_t hb = 0, hbAlias = 0;
                const bool hold = sdk::ai::HoldBlocked(e.holdAc.load(std::memory_order_acquire), hb, hbAlias);
                uint16_t gp[6] = {};   // its Ground chart path now (s6: 115 = the state whose enter sub_1D01A70 requests the idle)
                const bool gpOk = sdk::combat::fight::Path(human, gp);
                LOGI("[Own] replica corpse %08X: %s, death action %08X%s, current %08X ratio %.2f after %.2f s, %d replays, hold %s blocked %u last %08X path %s%u/%u/%u/%u/%u/%u ctx %d host %llu us\n", e.id,
                     end ? "held" : own ? "own" : "timeout", want, e.dieClip ? " (recorded clip)" : "", cur, r, el / 1e6, e.dieReplays,
                     hold ? "on" : "off", hb, hbAlias, gpOk ? "" : "?", gp[0], gp[1], gp[2], gp[3], gp[4], gp[5], e.ctxRc, (unsigned long long)now);
                e.life.store(3, std::memory_order_release);   // stays taken: no Release, its AI never resumes
                return;
            }
            if (want && stable && cur != want) {   // its own state took over: target the death action again after 2 updates
                if (++e.dieMiss >= 2) { e.dieMiss = 0; ++e.dieReplays; if (sdk::drive::PlayAlias(human, want, e.dieClip ? 0xFFFF : e.plan.channel, e.dieClip ? 0 : e.plan.layer, 0.0f)) s_dieReplay.fetch_add(1, std::memory_order_relaxed); }
            } else e.dieMiss = 0;
            if (e.dieClip) return;   // the clip is ours; the stream would replace it
            // else: the normal drive below (pose and the owner's actions)
        }
        if (life == 1) {   // the owner's death: back to the engine, then killed (v1 GuestKillMirrorEntity)
            sdk::combat::coordgate::Section g;   // E4 run 1: see the ReplicaDie=2 branch
            if (!g) return;
            if (e.taken) sdk::ai::Release(e.ent);
            e.taken = false;
            if (Cfg().replicaDie) {   // bug 1: the engine's own Dead context (it never stands up), its own death action and ragdoll
                sdk::ai::Kill(e.ent, false);
                const int d = sdk::ai::Die(e.ent);
                LOGI("[Own] replica die %08X body %p: %d (%s) host %llu us\n", e.id, e.ent, d, d == 1 ? "dead context" : d == 0 ? "die 0" :
                     d == -1 ? "not ground" : d == -2 ? "cannot die" : "no human", (unsigned long long)net::HostNowUs());
                if (d == 1) { e.life.store(3, std::memory_order_release); return; }   // no Take: the Dead context has no exit
                if (sdk::entity::HumanOf(e.ent)) sdk::ai::Kill(e.ent, true);         // the old clip as the fallback
            } else {
                sdk::ai::Kill(e.ent, true);
            }
            e.dyingUpdates = 0;
            e.life.store(2, std::memory_order_release);
            return;
        }
        if (life == 2) {
            if (++e.dyingUpdates >= 8) {
                sdk::combat::coordgate::Section g;
                if (!g) return;   // dyingUpdates stays >= 8: next update
                sdk::ai::Take(e.ent); e.taken = true; e.life.store(3, std::memory_order_release);
            }
            return;
        }
        if (life == 3) return;
        if (e.want.load(std::memory_order_acquire) != 1) {   // owner, unowned or leaving: its own AI
            if (e.taken) {   // the AI resumes next update
                sdk::combat::coordgate::Section g;
                if (!g) return;
                sdk::ai::Release(e.ent); e.taken = false; e.releasedUpdates = 0; return;
            }
            if (Cfg().ownCombat) {
                uint16_t path[6] = {};
                const bool readable = sdk::combat::fight::Path(human, path);
                const bool fighting = readable && path[2] == sdk::combat::fight::kPathFight;
                e.guardFocus.store(fighting ? sdk::combat::fight::FocusTarget(human) : nullptr, std::memory_order_release);
                e.guardPath.store(readable ? ((uint32_t)path[2] << 16) | path[4] : 0u, std::memory_order_release);
                if (e.releasedUpdates < 100000) ++e.releasedUpdates;
                // R-own-5 seed, after the stimuli: a guard not yet fighting enters a fight with our player once its state machine
                // runs again (S-combat-own run 5: the seed in the update that released the body met path 0/0, returned ok and did
                // nothing; nothing retried). Wait for path[2] != 0 up to ~90 own updates (~3 s), then give up (result 4).
                void* me = g_myEnt.load(std::memory_order_acquire);
                if (e.fightSeed.load(std::memory_order_acquire) == 1 && me) {
                    int res = 0;
                    bool direct = !Cfg().ownConflict;
                    // OwnConflict, the native reaction (S-combat-own runs 7-9: every native fighting guard reads AI logic slot 4
                    // = CLReaction with bit 4 set and FM status 1, the FightParams reaction; the seeded guards had none, and the
                    // stimuli were posted while the body was still taken, its behaviour off). Ask the tick for the stimuli once
                    // its AI runs again after the release, then give its own reaction ~2 s before the direct entry below.
                    if (Cfg().ownConflict) {
                        const int sd = e.stimDue.load(std::memory_order_acquire);
                        if (sd == 0) {
                            // its behaviour has run 2 updates (not its path: runs 5, 7, 9 read 0/0 for the provoked guard, run 9
                            // with an empty logic slot, so the reaction may be what restarts it)
                            if (e.releasedUpdates >= 2) { e.reactWait = 0; e.stimDue.store(1, std::memory_order_release); }
                            else if (e.releasedUpdates > 90) res = 4;
                        } else if (sd == 2) {
                            sdk::combat::fight::LogicInfo li;
                            if (sdk::combat::fight::Logic(e.ent, li) && li.bit4 && li.vt == sdk::combat::fight::kVtCLReaction) res = 5;
                            else if (++e.reactWait > 60) direct = true;
                        }
                    }
                    // The FM's own fight start first (S-combat-own runs 2-6: a seeded guard fought on its own state machine
                    // but sat at 0.8 m without attacking; the FM coordinates attacks only around its target record and
                    // gives order 2 only to status 1, neither of which the stimuli + EnterFight set)
                    if (direct && !res) {
                        if (readable && path[2] != 0 && !e.fmStarted) { e.fmStarted = true; e.fmStartOk.store(sdk::combat::fight::StartFightFM(e.ent, me) ? 1 : 2); }
                        if (fighting) res = 2;
                        else if (readable && path[2] != 0) res = sdk::combat::fight::EnterFight(human, me) ? 1 : 3;
                        else if (e.releasedUpdates > 90) res = 4;
                    }
                    if (res) { e.seedResult.store(res, std::memory_order_release); e.fightSeed.store(2, std::memory_order_release); e.deadPathUpdates = 0; }
                }
                // Unstick (S-combat-own runs 5, 7: the guard our player hit while it was a taken replica read path 0/0 after the
                // release and never got a fighter record): an engaged guard whose path stays 0 for ~45 own updates after its
                // seed is taken for one update and released again, then seeded again; at most 2 tries per engagement.
                if (e.fightSeed.load(std::memory_order_acquire) == 2 && e.engagedNow.load(std::memory_order_acquire)) {
                    if (!readable || path[2] == 0) {
                        sdk::combat::coordgate::Section g;   // deferred: deadPathUpdates keeps counting, tried next update
                        if (++e.deadPathUpdates > 45 && e.unstickTries < 2 && g) {
                            ++e.unstickTries; e.deadPathUpdates = 0;
                            if (sdk::ai::Take(e.ent)) e.taken = true;
                            e.fmStarted = false; e.stimDue.store(0, std::memory_order_release); e.reactWait = 0;
                            e.fightSeed.store(1, std::memory_order_release);
                            e.unstickDone.fetch_add(1, std::memory_order_acq_rel);
                        }
                    } else e.deadPathUpdates = 0;
                }
            }
            return;
        }
        const uint32_t s1 = e.plan.seq.load(std::memory_order_acquire);
        if (s1 & 1) return;
        HookMath::Transform m = e.plan.m;
        const uint32_t alias = e.plan.alias; const uint16_t channel = e.plan.channel; const int8_t layer = e.plan.layer;
        const float ratio = e.plan.ratio; const bool physics = e.plan.physics != 0; const bool valid = e.plan.valid != 0;
        void* const deckHull = e.plan.deck ? e.plan.hull : nullptr;
        float dlp[3], dlq[4]; memcpy(dlp, e.plan.lpos, sizeof(dlp)); memcpy(dlq, e.plan.lquat, sizeof(dlq));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (e.plan.seq.load(std::memory_order_relaxed) != s1 || !valid) return;
        if (!e.taken) {
            sdk::combat::coordgate::Section g;
            if (!g) return;
            if (!sdk::ai::Take(e.ent)) return;
            e.taken = true;
        }
        // Live 2026-12-12 (S-crewkeep arm 1 b, guest 25180, 659.75 s): the plan still named the partner's ghost hull after the
        // engine had removed it (629 s, ghost world-removed); ToWorld read the freed hull, npc::Drive wrote pos (nan, 1, 0)
        // ([Guard] line) and 0.9 s later a job thread hung in the navmesh walk sub_66A270 on NaN end points (full dump
        // hang-25180-214152, the live s6 hang's stack). The hull is resolved again here; a hull that is no longer the
        // ship's is not read and the body is not moved.
        if (deckHull) {
            if (deck::Resolve(e.deckRef) != deckHull) { ++s_deckStaleHull; return; }
            HookMath::Transform dm; if (deck::ToWorld(deckHull, dlp, dlq, dm)) m = dm; else return;   // [Coop] CrewDeck: the hull as drawn now
        }
        sdk::drive::Drive(e.ent, m, physics);
        float now[3];
        if (sdk::entity::Position(e.ent, now)) memcpy(e.actual, now, sizeof(now));
        if (alias && alias != e.lastAlias) {
            sdk::drive::PlayAlias(human, alias, channel, layer, ratio); e.lastAlias = alias;
            e.keepMiss = 0; e.keepFails = 0; e.keepAsked = false; e.playedAlias.store(alias, std::memory_order_relaxed);
        } else if (alias && Cfg().replicaAliasKeep && e.keepFails < kKeepFails) {
            // ReplicaAliasKeep (S-combat-own run 20): the taken body's own state (ground stage 1 here, 4 on the owner) put stand
            // actions (069A1764 / 069A28A2 / 069A21F8) over the streamed attack for 0.5-1.8 s, 24 % of samples. The same alias
            // again, at the owner's ratio, after 2 own updates without it. PlayAlias refuses the alias that is already current.
            // Run 21: some aliases never hold on the taken body (2E69401E: 05923BDB stays), so a try that did not hold 2 updates
            // later is a failure, and after 3 in a row this alias is left until the stream changes it.
            if (sdk::drive::CurrentAlias(human) != alias) {
                if (++e.keepMiss >= 2) {
                    e.keepMiss = 0;
                    if (e.keepAsked && ++e.keepFails >= kKeepFails) { e.keepAsked = false; g_keepGaveUp.fetch_add(1, std::memory_order_relaxed); }
                    else if (sdk::drive::PlayAlias(human, alias, channel, layer, ratio)) { e.keepAsked = true; g_reasserts.fetch_add(1, std::memory_order_relaxed); }
                    else ++e.keepFails;   // refused (bad layer / no action component): counts as a try
                }
            } else { e.keepMiss = 0; e.keepFails = 0; e.keepAsked = false; }
        }
        ++e.applies;
        return;
    }
}

void LogStats(uint64_t nowUs) {
    if (nowUs - g_lastStatsUs < kStatsUs) return;
    g_lastStatsUs = nowUs;
    int used = 0, mine = 0, bodies = 0, owner = 0, replica = 0, unowned = 0, driven = 0, untaken = 0, noBody = 0, owner40 = 0,
        replica40 = 0, loose40 = 0, remoteNoBody40 = 0, missing40 = 0, farOwner40 = 0, farReplica40 = 0;
    uint32_t applies = 0;
    float me[3]; const bool haveMe = avatar::LocalPos(me);
    for (Entry& e : g_e) {
        if (!e.used) continue;
        ++used; if (e.alloc == g_self) ++mine; if (e.ent) ++bodies;
        if (e.role == own::Role::Owner) ++owner; else if (e.role == own::Role::Replica) ++replica; else ++unowned;
        if (e.role == own::Role::Replica) {
            if (!e.ent) ++noBody;
            else if (e.taken) ++driven;
            else if (e.life.load() == 0 && net::HostNowUs() - e.roleSinceUs > 2000000) ++untaken;   // a replica whose AI still runs
        }
        if (haveMe) {
            const float* at = e.ent && e.haveSnap ? e.snap.pos : e.haveRx ? e.last.pos : e.annPos;
            if (Dist2(at, me) <= 1600.0f) {
                if (e.ent && e.role == own::Role::Owner) ++owner40;
                else if (e.ent && e.role == own::Role::Replica) ++replica40;
                // far: also beyond the release radius (57 m) from every other player, where R-own-3 gives it to us
                if (e.ent && e.role != own::Role::Unowned) {
                    bool isFar = true;
                    for (uint8_t p = 0; p < net::kMaxPeers && isFar; ++p) {
                        float pp[3];
                        if (p != g_self && net::PeerLive(p) && avatar::PeerPos(p, pp) && Dist2(at, pp) <= 57.0f * 57.0f) isFar = false;
                    }
                    if (isFar) { if (e.role == own::Role::Owner) ++farOwner40; else ++farReplica40; }
                }
                else if (!e.ent && e.life.load() == 0 && (!e.haveRx || !e.last.dead)) ++remoteNoBody40;
                // missing40: another machine's live guard (its owner streams it now) with no body here
                if (!e.ent && e.life.load() == 0 && e.haveRx && !e.last.dead && net::HostNowUs() - e.lastRxUs < 1000000) ++missing40;
            }
        }
        applies += e.applies; e.applies = 0;
    }
    if (haveMe) for (int j = 0; j < g_nLoose; ++j) { const sdk::ai::Guard* g = ScanRow(g_loose[j].ent); if (g && !g->dead && Dist2(g->pos, me) <= 1600.0f) ++loose40; }
    const own::Stats& t = g_table.stats();
    LOGI("[Stats] owned self=%u entries=%d mine=%d bodies=%d owner=%d replica=%d unowned=%d owner40=%d replica40=%d driven=%d "
         "untakenReplica=%d replicaNoBody=%d noBody40=%d missing40=%d loose40=%d alloc=%u pair=%u/%u/%u pairFail=%u merged=%u roleSync=%u annTx=%u annRx=%u applies=%u "
         "tx=%u rx=%u rxNotReplica=%u rxWrongSender=%u full=%u unloads=%u reloads=%u forgot=%u dmgReq=%u blocked=%u reported=%u "
         "shown=%u steps=%u stepsOver1m=%u stepMax=%.2f ftype match/mismatch/rej=%u/%u/%u die copy/held/clip/timeout/replay=%u/%u/%u/%u/%u | table announces=%llu claims=%llu refused=%llu held=%llu grants=%llu "
         "applied=%llu stale=%llu takeovers=%llu dmgFwd=%llu dmgDropped=%llu outcomes=%llu/%llu deaths=%llu bad=%llu postFails=%llu\n",
         g_self, used, mine, bodies, owner, replica, unowned, owner40, replica40, driven, untaken, noBody, remoteNoBody40, missing40, loose40, s_alloc,
         s_pairExact, s_pairNear, s_pairPos, s_pairFail, s_merged, s_roleSync, s_annTx, s_annRx, applies, s_tx, s_rx, s_rxNotReplica, s_rxWrongSender, s_full,
         s_unloads, s_reloads, s_forgot, s_dmgReq, s_blocked.load(), s_reported, s_shown, s_steps, s_stepsOver1, s_stepMax, s_typeMatch, s_typeMismatch, s_typeRej, s_dieCopy.load(), s_dieFrozen.load(), s_dieClip.load(), s_dieTimeout.load(), s_dieReplay.load(),
         (unsigned long long)t.announces, (unsigned long long)t.claimsSent, (unsigned long long)t.claimsRefused,
         (unsigned long long)t.claimsHeld, (unsigned long long)t.grantsSent, (unsigned long long)t.grantsApplied,
         (unsigned long long)t.grantsStale, (unsigned long long)t.takeovers, (unsigned long long)t.damageForwarded,
         (unsigned long long)t.damageDropped, (unsigned long long)t.outcomesSent, (unsigned long long)t.outcomesApplied,
         (unsigned long long)t.deaths, (unsigned long long)t.badEvents, (unsigned long long)t.postFails);
    // Lesson 116: the line above passes the logger's 480 bytes (log.cpp:12) before its ftype / die / table fields; it
    // keeps its shape (lesson 113) and these lines repeat the cut fields where a judge can read them.
    LOGI("[Stats] ownedtype ftype match/mismatch/rej=%u/%u/%u die copy/held/clip/timeout/replay=%u/%u/%u/%u/%u\n",
         s_typeMatch, s_typeMismatch, s_typeRej, s_dieCopy.load(), s_dieFrozen.load(), s_dieClip.load(), s_dieTimeout.load(),
         s_dieReplay.load());
    if (Cfg().replicaDieHold) {   // own line (lesson 116: the ownedtype line is judged and near the logger's cap)
        const sdk::ai::HoldStats h = sdk::ai::HoldCounters();
        LOGI("[Stats] deadhold holds=%u blocked=%u stale=%u full=%u\n", h.holds, h.blocked, h.stale, h.full);
    }
    if (Cfg().replicaDieContext)
        LOGI("[Stats] deadctx entered=%u notdead=%u refused=%u\n", s_ctxEntered.load(), s_ctxNotDead.load(), s_ctxRefused.load());
    if (Cfg().fighterTypeFallback)   // own line: the ownedtype line above is judged
        LOGI("[Stats] ownedtypefb fallback pick/pair=%u/%u\n", sdk::spawn::TypeFallbacks(), s_typeFbPair);
    if (sdk::combat::coordgate::Active()) {   // E4 run 1 crash gate (coordgate.h)
        const sdk::combat::coordgate::Stats g = sdk::combat::coordgate::Read();
        LOGI("[Stats] coordgate entered=%llu deferred=%llu forced=%llu coordRuns=%llu waits=%llu timeouts=%llu nested=%llu waitMaxUs=%u\n",
             (unsigned long long)g.entered, (unsigned long long)g.deferred, (unsigned long long)g.forced,
             (unsigned long long)g.coordRuns, (unsigned long long)g.coordWaits, (unsigned long long)g.coordTimeouts,
             (unsigned long long)g.nested, g.waitMaxUs);
    }
    LOGI("[Stats] ownedtable announces=%llu claims=%llu refused=%llu held=%llu grants=%llu applied=%llu stale=%llu takeovers=%llu "
         "dmgFwd=%llu dmgDropped=%llu outcomes=%llu/%llu deaths=%llu bad=%llu postFails=%llu\n",
         (unsigned long long)t.announces, (unsigned long long)t.claimsSent, (unsigned long long)t.claimsRefused,
         (unsigned long long)t.claimsHeld, (unsigned long long)t.grantsSent, (unsigned long long)t.grantsApplied,
         (unsigned long long)t.grantsStale, (unsigned long long)t.takeovers, (unsigned long long)t.damageForwarded,
         (unsigned long long)t.damageDropped, (unsigned long long)t.outcomesSent, (unsigned long long)t.outcomesApplied,
         (unsigned long long)t.deaths, (unsigned long long)t.badEvents, (unsigned long long)t.postFails);
    if (Cfg().ownJoinResync)
        LOGI("[Stats] ownhello tx=%u rx=%u dropped=%u resent=%u\n", s_helloTx, s_helloRx, s_helloDropped, s_helloResent);
    if (Cfg().assassinPair || Cfg().logDetect)
        LOGI("[Stats] asn seen=%u tests=%u ours=%u tx=%u rx=%u noBody=%u replayOk=%u replayNo=%u\n", s_asnSeen, s_asnTests, s_asnOurs,
             s_asnTx, s_asnRx, s_asnNoBody, s_asnReplayOk, s_asnReplayNo);
    s_tx = s_rx = s_pairFail = 0;
    if (Cfg().ownNear || Cfg().logDetect || Cfg().replicaBlind)
        LOGI("[Stats] ownnear blinded=%u on=%d claims=%llu grants=%llu held=%llu | detect starts=%u ours=%u latched=%u noEntry=%u dropped=%u\n", s_blinded.load(std::memory_order_relaxed), Cfg().ownNear,
             (unsigned long long)t.nearClaims, (unsigned long long)t.nearGrants, (unsigned long long)t.claimsHeld, s_detects, s_detectOurs,
             s_detectLatched, s_detectNoEntry, s_detectDropped);
    LOGI("[Stats] ownedfar owner40=%d replica40=%d aliasKeep=%u keepGaveUp=%u holdWrites=%u how hold/lin/spl/step/ext=%u/%u/%u/%u/%u deadRecv=%u\n", farOwner40, farReplica40, g_reasserts.load(std::memory_order_relaxed),
         g_keepGaveUp.load(std::memory_order_relaxed), s_holdWrites, s_how[1], s_how[2], s_how[3], s_how[4], s_how[5], sdk::combat::fight::DeadReceivers());
    if (Cfg().crewKeep) LOGI("[Stats] crewkeep held=%u built=%d quarantined=%d hidden=%u skipped=%u\n", s_keepHeld, g_builtN, g_quarN, s_quarHidden, s_quarSkipped);
    if (Cfg().logDeck) {   // live s7 (4 Adewales): owned bodies standing on one spot (< 0.3 m apart); who are they?
        int shown = 0, stacked = 0;
        for (const Entry& a : g_e) {
            if (!a.used || a.role != own::Role::Owner || !a.ent) continue;
            int nNear = 0;
            for (const Entry& b : g_e) if (&b != &a && b.used && b.ent && Dist2(a.actual, b.actual) < 0.09f) ++nNear;
            if (!nNear) continue;
            ++stacked;
            if (shown++ < 12)
                LOGI("[Stack] %08X owner body %p arch %04X keyKind %u key %016llX built %d quar %d jackdaw %d deck %u age %.1f s near %d at %.2f %.2f %.2f\n", a.id, a.ent, a.arch,
                     a.keyKind, (unsigned long long)a.key, IsBuilt(a.ent) ? 1 : 0, IsQuar(a.ent) ? 1 : 0, a.jackdawCrew ? 1 : 0, a.deckOwnKind,
                     (double)(net::HostNowUs() - a.roleSinceUs) * 1e-6, nNear, a.actual[0], a.actual[1], a.actual[2]);
        }
        if (stacked) LOGI("[Stats] stack owners=%d shown=%d\n", stacked, shown);
    }
    if (Cfg().crewDeck) LOGI("[Stats] crewdeck tx=%u plans=%u noHull=%u hides=%u showLate=%u claimHeld=%u staleHull=%u\n", s_deckTx, s_deckPlans, s_deckNoHull, s_deckHides, s_deckShowLate, s_deckClaimHeld, s_deckStaleHull);
    if (Cfg().crewDeck && Cfg().crewDeckDrawn) { const deck::DrawnStats ds = deck::Stats(); LOGI("[Stats] crewdeckdrawn undrawn=%u engPick=%u engOverride=%u\n", ds.undrawn, ds.engPick, ds.engOverride); }
    if (Cfg().statechartGuard) LOGI("[Stats] scguard calls=%u skipped=%u\n", sdk::combat::scguard::Calls(), sdk::combat::scguard::Skipped());
    {
        const sdk::combat::fight::HitCounts hc = sdk::combat::fight::Counts(1);
        LOGI("[Stats] owncombat engaged hit/focus/theirs=%u/%u/%u claims=%u held=%llu seeds=%u stim=%u enterOk=%u fighting=%u refused=%u noFsm=%u "
             "playerFde=%u playerHits=%u attackers=%u native=%u\n", c_engHit, c_engFocus, c_engTheirs, c_engClaims,
             (unsigned long long)g_table.stats().claimsHeld, c_seeds, c_seedStim, c_seedOk, c_seedFighting, c_seedRefused, c_seedNoFsm, hc.fde, hc.hits,
             hc.attackers, c_seedNative);
    }
    if (Cfg().replicaSpawn) {
        const sdk::spawn::Stats k = sdk::spawn::Get();
        LOGI("[Stats] replicas wants=%u attached=%u reused=%u orphans=%u reattached=%u graceUnloads=%u rebodyPaired=%u | spawnlib lib=%u libArch=%u wants=%u noSpec=%u throttle=%u fired=%u "
             "submitFail=%u built=%u timeouts=%u badSpec=%u unarmed=%u busy=%u dying=%u redirected=%u redirectFail=%u reqGone=%u fallback=%u blobSkipped=%u placeNull=%u\n",
             s_spawnWants, s_spawnAttached, s_spawnReused, s_spawnOrphans, s_reattached, s_graceUnloads, s_rebodyPaired, k.lib, k.libArch, k.wants, k.refusedNoSpec, k.refusedThrottle, k.fired,
             k.submitFail, k.built, k.timeouts, k.badSpec, k.unarmed, k.busy, k.dying, k.redirected, k.redirectFail, k.reqGone, k.fallback, k.blobSkipped, k.placeNull, k.tryCap);
    }
}

// ---- combat by ownership ([Coop] OwnCombat; coop-model.md R-own-4/5) ------------------------------------------------
// Our player fights a guard: a replica is claimed for us (an engagement claim, granted unless the owner's latch holds),
// an owned one is latched. A guard we get that way is seeded from our player (stimuli 8 sight + 257 fight trigger, then
// EnterFight on its own update), so its own AI fights our player natively here.
void Engaged(Entry& e, uint8_t by) {
    const bool fresh = !e.engagedUs || net::HostNowUs() - e.engagedUs > kLatchUs;
    if (fresh) e.unstickTries = 0;
    e.engagedUs = net::HostNowUs(); e.engagedBy = by;
    e.trackUntilUs = e.engagedUs + kTrackUs;   // the owner's side of S-combat-own C6/C7
    if (by == 1) ++c_engHit; else if (by == 2) ++c_engFocus; else ++c_engTheirs;
    if (e.role == own::Role::Replica) { g_table.Engage(e.id); ++c_engClaims; }
    if (fresh && s_edges < 800) {
        ++s_edges;
        LOGI("[Own] engage %08X by %s, role %s, host %llu us\n", e.id, by == 1 ? "our hit" : by == 2 ? "our focus" : "its focus on us",
             RoleName(e.role), (unsigned long long)net::HostNowUs());
    }
}

void CombatTick() {
    void* myEnt = sdk::world::LocalPlayerEntity();
    g_myEnt.store(myEnt, std::memory_order_release);
    sdk::combat::fight::Watch(1, myEnt);
    void* me = tick::PlayerHuman();
    uint16_t path[6];
    if (Cfg().ownCombat && me && sdk::combat::fight::Path(me, path) && path[2] == sdk::combat::fight::kPathFight) {   // our fight's focus
        if (Entry* e = ByEnt(sdk::combat::fight::FocusTarget(me))) Engaged(*e, 2);
    }
    for (Entry& e : g_e) {
        if (!e.used || !e.ent || !Cfg().ownCombat) continue;
        if (myEnt && e.role == own::Role::Owner && e.guardFocus.load(std::memory_order_acquire) == myEnt) Engaged(e, 3);
        if (e.seedPending && e.civRole) e.seedPending = false;   // CivilianRelay: no fight seeding on civilians / animals
        if (e.seedPending && e.role == own::Role::Owner && myEnt) {
            e.seedPending = false;
            e.fmStarted = false;
            e.stimDue.store(0, std::memory_order_release);
            if (Cfg().ownConflict) {
                if (s_edges < 800) { ++s_edges; LOGI("[Own] seed %08X: stimuli once its AI runs after the release, then its own reaction\n", e.id); }
            } else {
                const bool a = sdk::combat::stim::PostStim(myEnt, e.ent, 8), b = sdk::combat::stim::PostStim(myEnt, e.ent, 257);
                if (a || b) ++c_seedStim;
                if (s_edges < 800) { ++s_edges; LOGI("[Own] seed %08X from our player: stim 8 %d, 257 %d; fight entry on its own update\n", e.id, a ? 1 : 0, b ? 1 : 0); }
            }
            e.fightSeed.store(1, std::memory_order_release);
            ++c_seeds;
        }
        if (Cfg().ownConflict && myEnt && e.role == own::Role::Owner && e.stimDue.load(std::memory_order_acquire) == 1) {
            sdk::combat::fight::LogicInfo li;
            sdk::combat::fight::Logic(e.ent, li);
            const bool a = sdk::combat::stim::PostStim(myEnt, e.ent, 8), b = sdk::combat::stim::PostStim(myEnt, e.ent, 257);
            if (a || b) ++c_seedStim;
            e.stimDue.store(2, std::memory_order_release);
            if (s_edges < 800) {
                ++s_edges;
                LOGI("[Own] seed %08X from our player after the release: stim 8 %d, 257 %d | logic before %08X bit4 %u\n", e.id, a ? 1 : 0, b ? 1 : 0, li.vt, (unsigned)li.bit4);
            }
        }
        e.engagedNow.store(e.engagedUs && net::HostNowUs() - e.engagedUs < kLatchUs ? 1 : 0, std::memory_order_release);
        if (const int ud = e.unstickDone.exchange(0, std::memory_order_acq_rel)) {
            c_unsticks += (uint32_t)ud;
            if (s_edges < 800) { ++s_edges; LOGI("[Own] unstick %08X: path 0 after the seed; taken one update, released, seeded again\n", e.id); }
        }
        const int fs = e.fmStartOk.exchange(0, std::memory_order_acq_rel);
        if (fs) { if (fs == 1) ++c_fmStarts; if (s_edges < 800) { ++s_edges; LOGI("[Own] seed %08X: FM fight start %s\n", e.id, fs == 1 ? "called" : "refused (no world or FM)"); } }
        const int sr = e.seedResult.exchange(0, std::memory_order_acq_rel);
        if (sr) {
            if (sr == 1) ++c_seedOk; else if (sr == 2) ++c_seedFighting; else if (sr == 4) ++c_seedNoFsm; else if (sr == 5) ++c_seedNative; else ++c_seedRefused;
            if (s_edges < 800) {
                ++s_edges;
                LOGI("[Own] seed %08X: %s\n", e.id, sr == 1 ? "EnterFight ok" : sr == 2 ? "already fighting" : sr == 4 ? "no fight state machine after ~3 s (path 0)" :
                     sr == 5 ? "its own reaction (logic CLReaction, bit 4)" : "EnterFight refused");
            }
        }
    }
    // S-combat-own diagnostics (run 2: the handed-over guard focused our player ~1.5 s, 6 attacks, 0 hits): every second,
    // each owned guard our player fought in the last 20 s - its fight path and whom its fight focuses
    if (Cfg().ownCombat) {
        for (Entry& e : g_e) {
            if (!e.used || !e.ent || e.role != own::Role::Owner || !e.engagedUs || net::HostNowUs() - e.engagedUs > 20000000) continue;
            if (net::HostNowUs() - e.fightLogUs < 1000000) continue;
            e.fightLogUs = net::HostNowUs();
            void* f = e.guardFocus.load(std::memory_order_acquire);
            const uint32_t pth = e.guardPath.load(std::memory_order_acquire);
            void* pup = nullptr;   // the focus when it is a partner's body (N players: any partner, n-players.md s3)
            for (uint8_t p = 0; p < net::kMaxPeers && f && !pup; ++p) if (p != g_self && f == avatar::PuppetEntity(p)) pup = f;
            float me3[3]; const bool hm = avatar::LocalPos(me3);
            sdk::combat::fight::FmInfo fi;
            sdk::combat::fight::FmState(e.ent, myEnt, fi);
            sdk::combat::fight::LogicInfo li;
            sdk::combat::fight::Logic(e.ent, li);
            const uint32_t updNow = e.ownUpdates.load(std::memory_order_relaxed), upd = updNow - e.ownUpdatesLogged;
            e.ownUpdatesLogged = updNow;
            LOGI("[Own] fight %08X path %u/%u focus %s (%p) dist %.1f m | fm %08X target %08X%s rec %08X status %u recTarget %08X%s "
                 "token %u playerRec %08X stage %u | ai %08X bit4 %u logic %08X %08X (%s) child +%02X %s | upd %u hp %u dead %u host %llu us\n",
                 e.id, pth >> 16, pth & 0xFFFF,
                 !f ? "none" : f == myEnt ? "our player" : f == pup ? "the other player's body" : ByEnt(f) ? "a guard" : "other", f,
                 hm && e.haveSnap ? sqrtf(Dist2(e.snap.pos, me3)) : -1.0f, fi.fm, fi.fmTarget,
                 fi.fmTarget && fi.fmTarget == fi.otherRec ? " (our player)" : "", fi.rec, fi.status, fi.recTarget,
                 fi.recTarget && fi.recTarget == fi.otherRec ? " (our player)" : "", fi.token, fi.otherRec, (unsigned)e.snap.stage,
                 li.ai, (unsigned)li.bit4, li.slot4, li.vt,
                 li.vt == sdk::combat::fight::kVtCLConflict ? "CLConflict" : li.vt == sdk::combat::fight::kVtCLReaction ? "CLReaction" : li.vt ? "other" : "none",
                 (unsigned)li.childOff, li.childVt ? "CLConflict" : "-", upd, (unsigned)e.snap.hp, (unsigned)e.snap.dead, (unsigned long long)net::HostNowUs());
        }
    }
    const sdk::combat::fight::HitCounts hc = sdk::combat::fight::Counts(1);   // hits on our player: who
    if (hc.hits != g_lastHits) {
        g_lastHits = hc.hits;
        Entry* a = ByEnt(sdk::combat::fight::LastAttacker(1));
        if (c_hitLogs < 200) {
            ++c_hitLogs;
            LOGI("[Own] our player hit (%u) by %p = %08X (%s) host %llu us\n", hc.hits, sdk::combat::fight::LastAttacker(1), a ? a->id : 0u,
                 a ? RoleName(a->role) : "no entry", (unsigned long long)net::HostNowUs());
        }
    }
}

// A hand-over while this machine has no body (an owner's unload, R-own-7) changes the role in the table without an
// OnRole: keep every entry's role equal to the table's and log the edge, so the S-handover timelines are complete.
void SyncRoles() {
    for (Entry& e : g_e) {
        if (!e.used) continue;
        const own::Role r = g_table.RoleOf(e.id);
        if (r == e.role) continue;
        if (s_edges < 800) {
            ++s_edges;
            LOGI("[Own] key %016llX %s -> %s epoch %u host %llu us (no body here)\n", (unsigned long long)e.id, RoleName(e.role),
                 RoleName(r), g_table.EpochOf(e.id), (unsigned long long)net::HostNowUs());
        }
        e.role = r; e.roleSinceUs = net::HostNowUs(); ++s_roleSync;
        if (e.ent) e.want.store(r == own::Role::Replica ? 1 : 2, std::memory_order_release);
    }
}

// Our replica builds (engine/spawnlib): the body goes straight to the NetId it was built for, before any pairing can take
// it as a loose body. If that NetId got a body meanwhile (or ended), the build goes to another remote guard near our
// player that still has none (S-handover run 6: 15 of the host's 17 builds found their NetId taken); only with no such
// guard is it left to the engine (an orphan: one more local guard, logged with its reason).
Entry* OtherBodiless(const float at[3]) {
    float me[3];
    if (!avatar::LocalPos(me)) return nullptr;
    Entry* best = nullptr; float bestD = 1e30f;
    for (Entry& o : g_e) {
        if (!o.used || o.ent || o.alloc == g_self || !o.haveRx || o.last.dead || o.life.load() != 0) continue;
        if (net::HostNowUs() - o.lastRxUs > 1000000 || Dist2(o.last.pos, me) > 1600.0f) continue;
        const float d = Dist2(o.last.pos, at);
        if (d < bestD) { bestD = d; best = &o; }
    }
    return best;
}

void AttachBuilt() {
    uint32_t tag = 0; void* ent = nullptr;
    while (sdk::spawn::TakeBuilt(&tag, &ent)) {
        Entry* e = ById(tag);
        const char* why = !e ? "its NetId ended" : e->ent ? "its NetId has a body" : e->life.load() != 0 ? "its NetId died" : ByEnt(ent) ? "the body is held" : nullptr;
        if (why && !ByEnt(ent)) {
            float at[3];
            Entry* o = sdk::entity::Position(ent, at) ? OtherBodiless(at) : nullptr;
            if (o) { e = o; why = nullptr; ++s_spawnReused; }
        }
        if (why) {
            ++s_spawnOrphans;
            if (s_edges < 800) { ++s_edges; LOGI("[Own] replica build for %08X orphaned (%s): body %p %s\n", tag, why, ent, Cfg().crewKeep && !ByEnt(ent) ? "hidden (CrewKeep)" : "stays the engine's"); }
            if (Cfg().crewKeep && !ByEnt(ent)) { NoteBuilt(ent); Quarantine(ent); }
            continue;
        }
        // crash 0x006F5F88 (S-appearance run 2, 2026-12-06, host: owned::Tick -> AttachBuilt -> Attach -> HealthService ->
        // sub_6F5F70 read *(ent+0xE8) = 3): a body built for us and freed by the engine before this tick took it; the
        // engine calls in Attach need a live body (the same crash in S-fortcapture run 1)
        if (!sdk::entity::Alive(ent)) {
            ++s_spawnOrphans;
            if (s_edges < 800) { ++s_edges; LOGI("[Own] replica build for %08X dropped: body %p freed before it was taken\n", tag, ent); }
            continue;
        }
        sdk::ai::Guard g{};
        g.ent = ent; g.arch = sdk::entity::ArchOf(ent);
        if (!sdk::entity::Position(ent, g.pos)) { ++s_spawnOrphans; continue; }
        Attach(*e, g, 5);
        NoteBuilt(ent);
        e->noBodyUs = 0;
        ++s_spawnAttached;
        if (s_edges < 800) { ++s_edges; LOGI("[Own] replica built for %08X: body %p (class %04X, wanted %04X; type %d, wanted %d) at (%.1f, %.1f, %.1f)\n", tag, ent, g.arch, e->arch, Cfg().fighterType ? sdk::entity::FighterType(ent) : -1, (int)e->ftype, g.pos[0], g.pos[1], g.pos[2]); }
    }
}

// ---- detection starts (phase 3D, [Coop] OwnNear / [Log] Detect) ------------------------------------------------------
// The engine's CRLDetect start asks "who is the player?" (stim.h DetectObserver); the observer runs on engine threads and
// only fills this ring; the tick names the guard (its NetId and role here), logs the start and, for a guard we own whose
// detection targets our player, sets its latch (no claim moves it for kLatchUs).
struct DetectRec { std::atomic<uint32_t> seq{0}; void* obs = nullptr; void* target = nullptr; void* stim = nullptr; };
constexpr uint32_t kDetectRing = 64;
DetectRec g_det[kDetectRing];
std::atomic<uint32_t> g_detHead{0};
uint32_t g_detTail = 0, s_detectLines = 0;
constexpr uint32_t kDetectLineCap = 400;
void __cdecl OnDetect(void* obs, void* target, void* los) {   // engine threads
    const uint32_t i = g_detHead.fetch_add(1, std::memory_order_acq_rel);
    DetectRec& d = g_det[i % kDetectRing];
    d.obs = obs; d.target = target; d.stim = sdk::combat::stim::DetectTarget(los);   // +0x74 before the engine overwrites it: the stimulus's target
    d.seq.store(i + 1, std::memory_order_release);
}
const char* BodyName(void* b, void* myEnt) {
    if (!b) return "none";
    if (b == myEnt) return "our player";
    for (uint8_t p = 0; p < net::kMaxPeers; ++p) if (p != g_self && b == avatar::PuppetEntity(p)) return "the other player's body";
    return ByEnt(b) ? "a guard" : "other";
}
// Sight retargets (Log.Detect, phase 3D diagnostic): does a guard's own perception run on this copy, and does it see our
// player? Every 2 s, each guard within 30 m of our player: its retargets, those aimed at our player, and how many of those
// read the previous evaluation as visible (stim.h SightFlags bit 2).
struct SightRec { std::atomic<uint32_t> seq{0}; void* obs = nullptr; void* target = nullptr; uint32_t flags = 0; };
constexpr uint32_t kSightRing = 512;
SightRec g_sight[kSightRing];
std::atomic<uint32_t> g_sightHead{0};
uint32_t g_sightTail = 0, s_sightLines = 0, s_sightDropped = 0;
constexpr uint32_t kSightLineCap = 1500;
void __cdecl OnRetarget(void* obs, void* target, void* los) {   // engine threads
    const uint32_t i = g_sightHead.fetch_add(1, std::memory_order_acq_rel);
    SightRec& d = g_sight[i % kSightRing];
    d.obs = obs; d.target = target; d.flags = sdk::combat::stim::SightFlags(los);
    d.seq.store(i + 1, std::memory_order_release);
}
void SightTick(void* myEnt) {
    const uint32_t head = g_sightHead.load(std::memory_order_acquire);
    if (head - g_sightTail > kSightRing) { s_sightDropped += head - g_sightTail - kSightRing; g_sightTail = head - kSightRing; }
    while (g_sightTail != head) {
        SightRec& d = g_sight[g_sightTail % kSightRing];
        if (d.seq.load(std::memory_order_acquire) != g_sightTail + 1) break;
        ++g_sightTail;
        if (Entry* e = ByEnt(d.obs)) { ++e->sightN; if (d.target == myEnt) { ++e->sightOurs; if (d.flags & 2) ++e->sightSees; } }
    }
    float me[3];
    if (!avatar::LocalPos(me)) return;
    const uint64_t now = net::HostNowUs();
    // awareness markers (npc.h Aware) of every guard within 30 m of our player, on each change, at most every 50 ms
    static uint64_t s_awareUs = 0;
    static uint32_t s_awareLines = 0;
    if (now - s_awareUs >= 50000) {
        s_awareUs = now;
        for (Entry& e : g_e) {
            if (!e.used || !e.ent || !e.haveSnap || Dist2(e.snap.pos, me) > 900.0f) continue;
            sdk::ai::Aware a;
            if (!sdk::ai::AwarenessOf(e.ent, a)) continue;
            if (e.haveAware && a.s7c == e.aware.s7c && a.s7e == e.aware.s7e && a.react == e.aware.react) continue;
            if (s_awareLines < 3000) {
                ++s_awareLines;
                LOGI("[Own] aware %08X role %s: 7C %u -> %u, 7E %u -> %u, react %u -> %u, dist %.1f m host %llu us\n", e.id, RoleName(e.role),
                     e.haveAware ? (unsigned)e.aware.s7c : 0u, (unsigned)a.s7c, e.haveAware ? (unsigned)e.aware.s7e : 0u, (unsigned)a.s7e,
                     e.haveAware ? (unsigned)e.aware.react : 0u, (unsigned)a.react, sqrtf(Dist2(e.snap.pos, me)), (unsigned long long)now);
            }
            e.aware = a; e.haveAware = true;
        }
    }
    for (Entry& e : g_e) {
        if (!e.used || !e.ent || !e.haveSnap || s_sightLines >= kSightLineCap || now - e.sightLogUs < 2000000) continue;
        const float d2 = Dist2(e.snap.pos, me);
        if (d2 > 900.0f) continue;
        e.sightLogUs = now; ++s_sightLines;
        LOGI("[Own] sight %08X role %s: checks %u, on our player %u, sees it %u, dist %.1f m, stage %u host %llu us\n", e.id, RoleName(e.role),
             e.sightN, e.sightOurs, e.sightSees, sqrtf(d2), (unsigned)e.snap.stage, (unsigned long long)now);
        e.sightN = e.sightOurs = e.sightSees = 0;
    }
}

// ---- ReplicaBlind (phase 3E, R-own-2): taken replica bodies see no player ------------------------------------------
// The tick publishes the bodies this machine drives for another machine's guards (double buffer); the sight chooser
// (engine threads, stim.h) answers null for those observers, which the three sites turn into the engine's empty handle.
struct BlindSnap { uintptr_t ent[kMax]; int n; };
DoubleBuf<BlindSnap> g_blind;
void PublishBlind() {
    BlindSnap& b = g_blind.BeginWrite();
    b.n = 0;
    for (const Entry& e : g_e) if (e.used && e.ent && e.role == own::Role::Replica && b.n < kMax) b.ent[b.n++] = (uintptr_t)e.ent;
    g_blind.Publish();
}
void* __cdecl BlindChoose(void* obs, void* player, int, void*) {   // engine threads
    bool hit = false;
    { DoubleBuf<BlindSnap>::Reader b(g_blind); for (int i = 0; i < b->n; ++i) if (b->ent[i] == (uintptr_t)obs) { hit = true; break; } }
    if (hit) { s_blinded.fetch_add(1, std::memory_order_relaxed); return nullptr; }
    return player;
}

void DetectTick() {
    void* myEnt = sdk::world::LocalPlayerEntity();
    const uint32_t head = g_detHead.load(std::memory_order_acquire);
    if (head - g_detTail > kDetectRing) { s_detectDropped += head - g_detTail - kDetectRing; g_detTail = head - kDetectRing; }
    while (g_detTail != head) {
        DetectRec& d = g_det[g_detTail % kDetectRing];
        if (d.seq.load(std::memory_order_acquire) != g_detTail + 1) break;   // still being written
        ++g_detTail; ++s_detects;
        Entry* e = ByEnt(d.obs);
        float me[3]; const bool hm = avatar::LocalPos(me);
        const float dist = e && e->haveSnap && hm ? sqrtf(Dist2(e->snap.pos, me)) : -1.0f;
        const bool ours = d.target && d.target == myEnt;
        if (ours) ++s_detectOurs;
        if (!e) ++s_detectNoEntry;
        if (e && ours && e->role == own::Role::Owner) { e->detectUs = net::HostNowUs(); ++s_detectLatched; }
        if (s_detectLines < kDetectLineCap) {
            ++s_detectLines;
            if (e) LOGI("[Own] detect %08X start: role %s, target %s, stim target %s, dist %.1f m host %llu us\n", e->id, RoleName(e->role),
                        BodyName(d.target, myEnt), BodyName(d.stim, myEnt), dist, (unsigned long long)net::HostNowUs());
            else LOGI("[Own] detect (no entry) body %p start: target %s, stim target %s host %llu us\n", d.obs, BodyName(d.target, myEnt),
                      BodyName(d.stim, myEnt), (unsigned long long)net::HostNowUs());
        }
    }
}

// ---- AssassinPair (phase 3E): the victim's paired animation on every copy -------------------------------------------
// Our player's assassination (engine/assassin's watch on 0x01411E80: a real request, answered 1 or 2, killer = our player)
// of a guard with a NetId: that body runs the pair natively here (pair 3: no drive, no generic kill, our hit's request goes
// to the owner but the write is not blocked), and every peer gets kAssassin. A peer's body of that NetId (replica or
// owner) is released and plays the victim's half with our puppet as the killer (sdk::combat::assassin::Replay).
constexpr uint64_t kPairUs = 10000000;   // a pair that has not killed its body in 10 s goes back to the normal path

void OnAssassin(const net::InEvent& in) {
    if (!Cfg().assassinPair) return;
    net::Reader rd(in.ev.data, in.ev.len);
    sdk::combat::assassin::Params p{};
    for (float& f : p.a) f = rd.F32();
    for (float& f : p.b) f = rd.F32();
    p.type = rd.U32(); p.side = rd.U32(); p.f9 = rd.F32(); p.b8 = rd.U8();
    if (!rd.ok()) return;
    p.b10 = 1; p.b11 = 0;   // the paired death, not a test (the killer's copy already had its answer)
    ++s_asnRx;
    Entry* e = ById(in.ev.netId);
    if (!e || !e->ent || e->pair.load() != 0 || e->life.load() != 0) {
        ++s_asnNoBody;
        if (s_asnLines < 200) { ++s_asnLines; LOGI("[Asn] pair %08X from peer %u: no live body here (%s) host %llu us\n", in.ev.netId, in.peer,
                                                    !e ? "no entry" : !e->ent ? "no body" : e->pair.load() ? "pair running" : "dying",
                                                    (unsigned long long)net::HostNowUs()); }
        return;
    }
    // One pair per killer at a time. Two-machine run 1's retry (2026-12-07, host crash context 21160_1): the guest's
    // double assassination sent two pairs 5 us apart (00000016, 00000017); the host's replay with one puppet as the killer
    // of both read null in the engine (eip 0x014F3CDC, under DoAssassinate 0x01D790F0 <- AssassinationRequest
    // 0x01411E80 called by this module). UNVERIFIED that the second pair is the cause; one pair at a time is safe either
    // way: the other victim dies on the normal path (the owner's death report, generic kill).
    for (const Entry& o : g_e)
        if (o.used && &o != e && o.pairPeer == in.peer && o.pair.load(std::memory_order_acquire) != 0) {
            ++s_asnNoBody;
            if (s_asnLines < 200) { ++s_asnLines; LOGI("[Asn] pair %08X from peer %u: pair %08X of that killer still running: normal path host %llu us\n",
                                                        in.ev.netId, in.peer, o.id, (unsigned long long)net::HostNowUs()); }
            return;
        }
    e->pairP = p; e->pairPeer = in.peer; e->pairUs = net::HostNowUs(); e->pairLogged = false; e->pairAnswer.store(0);
    e->pairBody.store(e->ent, std::memory_order_relaxed); e->pairNoPuppet.store(0); e->pairKillerStep.store(-1);
    if (avatar::PuppetEntity(in.peer)) { avatar::SetPuppetFight(in.peer, true); e->pairFight = true; }   // its own FSM animates it
    else e->pairNoPuppet.store(1);
    e->pair.store(1, std::memory_order_release);
    if (s_asnLines < 200) { ++s_asnLines; LOGI("[Asn] pair %08X from peer %u: role %s, body %p, type %u, taken %d host %llu us\n", e->id, in.peer,
                                                RoleName(e->role), e->ent, p.type, e->taken ? 1 : 0, (unsigned long long)e->pairUs); }
}

// The killer's puppet's own update (avatar::SetPuppetHook): once its fight mode has settled (its own state machine
// animates it), the engine's whole sequence with it as the killer and the released body as the victim; if its
// CanAssassinate says no, the victim's half alone with the killer's copy's parameters.
void PairPuppetHook(unsigned char peer, void* ent, void*) {
    if (avatar::PuppetBhv(peer) != 1) return;
    for (Entry& e : g_e) {
        if (!e.used || e.pair.load(std::memory_order_acquire) != 2 || e.pairPeer != peer || e.pairNoPuppet.load()) continue;
        int claim = 2;   // the victim's own update may run it alone (the tick set pairNoPuppet meanwhile)
        if (!e.pair.compare_exchange_strong(claim, 5, std::memory_order_acq_rel)) continue;
        void* body = e.pairBody.load(std::memory_order_relaxed);
        if (!body || !sdk::entity::StillIs(e.handle, body)) { e.pairAnswer.store(-2); PairDone(e, 4); continue; }
        sdk::combat::assassin::Params p{};
        int32_t ans = 0;
        const int step = sdk::combat::assassin::Assassinate(ent, body, p, ans, Cfg().assassinPairExact ? &e.pairP : nullptr);
        e.pairKillerStep.store(step); e.pairKillerType.store(p.type);
        if (step == 0) { e.pairAnswer.store(1); PairDone(e, 3); continue; }
        if (step == 4) { e.pairAnswer.store(ans ? ans : -4); PairDone(e, 4); continue; }   // the victim said no
        const int r = sdk::combat::assassin::Replay(ent, body, e.pairP, ans);   // the puppet cannot assassinate: the victim's half
        e.pairAnswer.store(r == 0 ? 1 : (ans ? ans : -4));
        PairDone(e, r == 0 ? 3 : 4);
    }
}

void AssassinTick() {
    sdk::combat::assassin::Seen seen[16];
    const int n = sdk::combat::assassin::Drain(seen, 16);
    void* me = sdk::world::LocalPlayerEntity();
    const uint64_t hostNow = net::HostNowUs();
    for (int i = 0; i < n; ++i) {
        const sdk::combat::assassin::Seen& s = seen[i];
        ++s_asnSeen;
        if (s.p.b11) { ++s_asnTests; continue; }   // a test (the AssassinTask asks while it shows the prompt): counted only
        Entry* e = ByEnt(s.victim);
        const bool ours = me && s.killer == me;
        if ((Cfg().logDetect || Cfg().assassinPair) && s_asnLines < 200) {
            ++s_asnLines;
            LOGI("[Asn] seen killer %s victim %08X (%s) answer %d type %u test %u force %u host %llu us\n", ours ? "self" : "other",
                 e ? e->id : 0u, e ? RoleName(e->role) : "no entry", s.answer, s.p.type, s.p.b11, s.p.b10, (unsigned long long)hostNow);
        }
        if (!ours || s.p.b11 || (s.answer != 1 && s.answer != 2) || !e) continue;
        ++s_asnOurs;
        if (!Cfg().assassinPair) continue;
        e->pairPeer = g_self; e->pairUs = hostNow; e->pairLogged = true;
        e->pair.store(3, std::memory_order_release);
        net::Event ev; ev.type = wire::kAssassin; ev.netId = e->id;
        net::Writer w(ev.data, sizeof(ev.data));
        for (float f : s.p.a) w.F32(f);
        for (float f : s.p.b) w.F32(f);
        w.U32(s.p.type); w.U32(s.p.side); w.F32(s.p.f9); w.U8(s.p.b8);
        ev.len = (uint8_t)w.size();
        const bool sent = net::PostEvent(net::kAllPeers, ev);
        if (sent) ++s_asnTx;
        if (s_asnLines < 200) { ++s_asnLines; LOGI("[Asn] start %08X: our kill, role %s, type %u, answer %d, sent %d host %llu us\n", e->id,
                                                    RoleName(e->role), s.p.type, s.answer, sent ? 1 : 0, (unsigned long long)hostNow); }
    }
    if (!Cfg().assassinPair) return;
    for (Entry& e : g_e) {
        if (!e.used) continue;
        const int pr = e.pair.load(std::memory_order_acquire);
        // the killer's puppet leaves fight mode 4 s after the pair began (the kill animations are ~2-3 s), or at once if
        // the pair is over or refused
        if (e.pairFight && (pr == 0 || pr == 4 || (pr == 3 && hostNow - e.pairUs > 4000000))) {
            avatar::SetPuppetFight(e.pairPeer, false); e.pairFight = false;
        }
        if (pr == 0) continue;
        if (pr == 2 && !e.pairNoPuppet.load() && hostNow - e.pairUs > 1000000) {   // no settled puppet in 1 s: the victim alone
            e.pairNoPuppet.store(1, std::memory_order_release);
            if (s_asnLines < 200) { ++s_asnLines; LOGI("[Asn] pair %08X: peer %u's puppet not in fight mode after 1 s (bhv %d): the victim's half alone host %llu us\n",
                                                        e.id, e.pairPeer, avatar::PuppetBhv(e.pairPeer), (unsigned long long)hostNow); }
        }
        if ((pr == 3 || pr == 4) && !e.pairLogged) {
            e.pairLogged = true;
            const int a = e.pairAnswer.load(std::memory_order_acquire);
            if (pr == 3) ++s_asnReplayOk; else ++s_asnReplayNo;
            if (s_asnLines < 200) { ++s_asnLines; LOGI("[Asn] replay %08X: %s (answer %d; the puppet's Assassinate step %d type %u, the killer's type %u) by peer %u's puppet, %.3f s after the event host %llu us\n",
                                                        e.id, pr == 3 ? "the pair runs" : "refused", a, e.pairKillerStep.load(), e.pairKillerType.load(),
                                                        e.pairP.type, e.pairPeer, (hostNow - e.pairUs) / 1e6, (unsigned long long)hostNow); }
            if (Cfg().assassinPairExact && e.pairKillerStep.load() == 0 && s_asnLines < 200) {   // own line (lesson 113)
                ++s_asnLines;
                LOGI("[Asn] replay %08X exact: the killer copy's params a=(%.2f %.2f %.2f) b=(%.2f %.2f %.2f) type %u side %u\n",
                     e.id, e.pairP.a[0], e.pairP.a[1], e.pairP.a[2], e.pairP.b[0], e.pairP.b[1], e.pairP.b[2], e.pairP.type, e.pairP.side);
            }
        }
        if (pr == 4) { int x = 4; e.pair.compare_exchange_strong(x, 0, std::memory_order_acq_rel); continue; }   // normal path: drive, generic kill on death
        if (pr != 5 && hostNow - e.pairUs > kPairUs && !(e.haveSnap && e.snap.dead)) {
            if (s_asnLines < 200) { ++s_asnLines; LOGI("[Asn] pair %08X: body not dead %.1f s after the pair began, back to the normal path host %llu us\n",
                                                        e.id, (hostNow - e.pairUs) / 1e6, (unsigned long long)hostNow); }
            // a replica its owner reported dead meanwhile (pair 3 made it a corpse without a kill) gets the generic kill
            if (e.role == own::Role::Replica && e.ent && e.life.load() == 3) e.life.store(1, std::memory_order_release);
            int x = pr; e.pair.compare_exchange_strong(x, 0, std::memory_order_acq_rel);   // not over a claim made meanwhile
        }
    }
}

// S-combat-own C6/C7 (the replica side): every scan (20 Hz), a guard our player engaged (owner side) or that we handed
// away (watcher side) logs where its body is here and what it plays, in host time. The judge pairs the two copies' lines
// by NetId and host time. "played" is the alias the replica's own update last asked for (0 on the owner).
uint32_t s_track = 0;
void Track() {
    const uint64_t hostNow = net::HostNowUs();
    float me[3]; const bool haveMe = avatar::LocalPos(me);
    for (Entry& e : g_e) {
        if (s_track >= kTrackCap) return;
        if (!e.used || !e.ent || !e.haveSnap || e.lastSeenUs != g_lastScanUs || e.role == own::Role::Unowned) continue;
        // 3E (S-assassin): with Log.Detect, also every guard within 12 m of our player, so a victim's paired animation is
        // on record on the owner too
        if (hostNow >= e.trackUntilUs && !(Cfg().logDetect && haveMe && Dist2(e.snap.pos, me) <= 144.0f)) continue;
        ++s_track;
        LOGI("[Own] track %08X %s pos %.2f %.2f %.2f alias %08X played %08X stage %u hp %u dead %u host %llu us\n", e.id, RoleName(e.role),
             e.snap.pos[0], e.snap.pos[1], e.snap.pos[2], e.snap.alias, e.role == own::Role::Replica ? e.playedAlias.load(std::memory_order_relaxed) : 0u,
             (unsigned)e.snap.stage, (unsigned)e.snap.hp, (unsigned)e.snap.dead, (unsigned long long)hostNow);
    }
}

// [Log] Crowd (2026-12-05, the owner: sync the hireable dancers (courtesans) and brutes (mercenaries)): once a second, every
// NPC human within 25 m of our player, fighters or not, with its entity +0x9C kind / role, class tag, fight type, health,
// action and whether this table knows it; a line per body whose description changed. Read-only (npc::Scan, pure reads).
void CrowdTick(uint64_t nowUs) {
    static uint64_t s_last = 0; static uint32_t s_lines = 0;
    struct Seen { void* ent; uint32_t sig; };
    static Seen s_seen[96]; static int s_nSeen = 0;
    if (nowUs - s_last < 1000000 || s_lines >= 6000) return;
    s_last = nowUs;
    float me[3];
    if (!avatar::LocalPos(me)) return;
    float c[1][3] = { { me[0], me[1], me[2] } };
    static sdk::ai::Guard g[96];
    const int n = sdk::ai::Scan(c, 1, 25.0f, false, g, 96);
    Seen next[96]; int nn = 0;
    for (int i = 0; i < n; ++i) {
        bool own = false;
        const uint32_t id = owned::NetIdOf(g[i].ent, &own);
        const int ft = sdk::entity::FighterType(g[i].ent);
        uint32_t sig = 2166136261u;
        const uint32_t parts[6] = { g[i].kind, g[i].role, g[i].arch, (uint32_t)ft, id, g[i].dead };
        for (uint32_t v : parts) sig = (sig ^ v) * 16777619u;
        bool known = false;
        for (int k = 0; k < s_nSeen; ++k) if (s_seen[k].ent == g[i].ent && s_seen[k].sig == sig) { known = true; break; }
        if (nn < 96) next[nn++] = Seen{ g[i].ent, sig };
        if (known || s_lines >= 6000) continue;
        ++s_lines;
        const float d = sqrtf(Dist2(g[i].pos, me));
        uint64_t sk = 0; uint8_t skKind = 0xFF;
        const bool haveSk = sdk::spawn::keys::Of(g[i].ent, &sk, &skKind);
        LOGI("[Crowd] body %p kind %u role %u%s class %04X type %d hp %u/%u dead %u stage %u alias %08X netId %08X%s %.1f m at (%.1f, %.1f, %.1f) objId %016llX spawnKey %016llX kind %d host %llu us\n",
             g[i].ent, g[i].kind, g[i].role, sdk::ai::IsFighterRole(g[i].role) ? " (fighter)" : "", g[i].arch, ft, g[i].hp, g[i].maxHp, g[i].dead,
             g[i].stage, g[i].alias, id, id ? (own ? " ours" : " replica") : "", d, g[i].pos[0], g[i].pos[1], g[i].pos[2],
             (unsigned long long)g[i].objId, (unsigned long long)sk, haveSk ? (int)skKind : -1, (unsigned long long)net::HostNowUs());
    }
    // bodies Scan skips (no AI health service): class tag and +0x9C only
    static sdk::ai::Body b[96];
    const int nb = sdk::ai::Bodies(me, 25.0f, b, 96);
    for (int i = 0; i < nb; ++i) {
        bool inScan = false;
        for (int k = 0; k < n && !inScan; ++k) inScan = g[k].ent == b[i].ent;
        if (inScan) continue;
        const uint32_t kr = mem::ReadOr<uint32_t>((uintptr_t)b[i].ent + 0x9C, 0);
        const int ft = sdk::entity::FighterType(b[i].ent);
        uint32_t sig = 2166136261u;
        const uint32_t parts[3] = { kr, b[i].arch, (uint32_t)ft };
        for (uint32_t v : parts) sig = (sig ^ v) * 16777619u;
        bool known = false;
        for (int k = 0; k < s_nSeen; ++k) if (s_seen[k].ent == b[i].ent && s_seen[k].sig == sig) { known = true; break; }
        if (nn < 96) next[nn++] = Seen{ b[i].ent, sig };
        if (known || s_lines >= 6000) continue;
        ++s_lines;
        LOGI("[Crowd] body %p (no health service) kind %u role %u class %04X type %d %.1f m at (%.1f, %.1f, %.1f) host %llu us\n", b[i].ent, kr & 7u,
             (kr >> 3) & 0x3Fu, b[i].arch, ft, sqrtf(Dist2(b[i].pos, me)), b[i].pos[0], b[i].pos[1], b[i].pos[2], (unsigned long long)net::HostNowUs());
    }
    memcpy(s_seen, next, sizeof(Seen) * (size_t)nn); s_nSeen = nn;
}

// [Log] Hire (2026-12-05, dancers / brutes): what the engine changes when a group is hired or dismissed. Once a second:
// (1) once, a histogram of every coordinator logic class near and far (sdk::combat::coord::Collect); (2) every
// GcLGroupManipulation (0x02725CF0, size 0x1E0): a dump of its nonzero dwords when first seen, then the dwords that changed,
// and its member list (+0x198 array of 8-byte entries, u16 count +0x19E, per its destructor sub_1BE2630 -> sub_128E040),
// each entry's first dword read as a handle (*hc = object) and matched to a nearby body; (3) courtesan / mercenary bodies
// (role 4 / 5, sub_1406C70) within 40 m: the dwords that changed in their BhvGenericNPC component [0, 0x100) and EntityAI
// [0, 0x100). Read-only.
void HireTick(uint64_t nowUs) {
    static uint64_t s_last = 0; static uint32_t s_lines = 0;
    constexpr uint32_t kCap = 12000;
    if (nowUs - s_last < 1000000 || s_lines >= kCap) return;
    s_last = nowUs;
    float me[3];
    if (!avatar::LocalPos(me)) return;
    const unsigned long long hostNow = (unsigned long long)net::HostNowUs();
    static sdk::combat::coord::Logic L[256];
    static bool s_hist = false;
    if (!s_hist) {
        const int n = sdk::combat::coord::Collect(L, 256, 0);
        if (n > 0) {
            s_hist = true;
            uint32_t vts[64], cnt[64]; int d = 0;
            for (int i = 0; i < n; ++i) {
                int k = 0; while (k < d && vts[k] != L[i].vt) ++k;
                if (k == d && d < 64) { vts[d] = L[i].vt; cnt[d] = 0; ++d; }
                if (k < d) ++cnt[k];
            }
            LOGI("[Hire] coordinators %d, %d logic classes host %llu us\n", n, d, hostNow);
            for (int k = 0; k < d; ++k) { ++s_lines; LOGI("[Hire] logic vt %08X n %u\n", vts[k], cnt[k]); }
        }
    }
    struct Snap { void* logic; uint32_t d[0x78]; uint32_t mem[16]; int nmem; bool used; };
    static Snap s[16];
    const int ng = sdk::combat::coord::Collect(L, 64, sdk::combat::coord::kVtGroupManipulation);
    for (int i = 0; i < ng; ++i) {
        int k = 0;
        while (k < 16 && !(s[k].used && s[k].logic == L[i].logic)) ++k;
        const bool fresh = k == 16;
        if (fresh) { k = 0; while (k < 16 && s[k].used) ++k; if (k == 16) continue; }
        Snap& sn = s[k];
        uint32_t cur[0x78];
        if (!mem::Read(L[i].logic, cur, sizeof(cur))) continue;
        const float dm = sqrtf(Dist2(L[i].pos, me));
        if (fresh) {
            sn.used = true; sn.logic = L[i].logic; sn.nmem = -1;
            ++s_lines;
            LOGI("[Hire] group logic %p ent %p at (%.1f, %.1f, %.1f) %.1f m host %llu us\n", L[i].logic, L[i].ent, L[i].pos[0], L[i].pos[1], L[i].pos[2], dm, hostNow);
            for (int o = 0; o < 0x78; o += 8) {
                bool any = false; for (int j = 0; j < 8; ++j) any |= cur[o + j] != 0;
                if (!any) continue;
                ++s_lines;
                LOGI("[Hire] group %p +%03X: %08X %08X %08X %08X %08X %08X %08X %08X\n", L[i].logic, o * 4, cur[o], cur[o + 1], cur[o + 2], cur[o + 3],
                     cur[o + 4], cur[o + 5], cur[o + 6], cur[o + 7]);
            }
        } else {
            int shown = 0;
            for (int o = 0; o < 0x78 && shown < 24; ++o) {
                if (cur[o] == sn.d[o]) continue;
                ++shown; ++s_lines;
                LOGI("[Hire] group %p +%03X %08X -> %08X (%.1f m) host %llu us\n", L[i].logic, o * 4, sn.d[o], cur[o], dm, hostNow);
            }
        }
        memcpy(sn.d, cur, sizeof(cur));
        // the member list
        const uint32_t arr = cur[0x198 / 4];
        const int cntm = (int)(cur[0x19C / 4] >> 16);   // u16 at +0x19E
        uint32_t m[16] = {}; int nm = cntm < 0 ? 0 : cntm > 8 ? 8 : cntm;
        if (arr && nm) mem::Read((const void*)(uintptr_t)arr, m, nm * 8u);
        if (nm != sn.nmem || memcmp(m, sn.mem, sizeof(m)) != 0) {
            sn.nmem = nm; memcpy(sn.mem, m, sizeof(m));
            ++s_lines;
            LOGI("[Hire] group %p members %d (raw count %d) array %08X host %llu us\n", L[i].logic, nm, cntm, arr, hostNow);
            for (int j = 0; j < nm; ++j) {
                const uint32_t hc = m[2 * j], e = hc ? mem::ReadOr<uint32_t>(hc, 0) : 0;
                const uint32_t kr = e ? mem::ReadOr<uint32_t>(e + 0x9C, 0) : 0;
                float p[3] = {};
                const bool hp = e && sdk::entity::Position((void*)(uintptr_t)e, p);
                ++s_lines;
                LOGI("[Hire]   member %d: %08X %08X -> ent %08X kind %u role %u at (%.1f, %.1f, %.1f) %.1f m\n", j, m[2 * j], m[2 * j + 1], e, kr & 7u,
                     (kr >> 3) & 0x3Fu, p[0], p[1], p[2], hp ? sqrtf(Dist2(p, me)) : -1.0f);
            }
        }
    }
    // courtesan / mercenary bodies
    struct BSnap { void* ent; uint32_t b[0x40], a[0x40]; bool used; uint64_t seenUs; };
    static BSnap bs[24];
    float c[1][3] = { { me[0], me[1], me[2] } };
    static sdk::ai::Guard g[96];
    const int n = sdk::ai::Scan(c, 1, 40.0f, false, g, 96);
    for (int i = 0; i < n; ++i) {
        if (g[i].role != 4 && g[i].role != 5) continue;
        uint32_t bhv = 0, ai = 0;
        if (!sdk::entity::BhvAi(g[i].ent, bhv, ai) || !bhv) continue;
        uint32_t b[0x40] = {}, a[0x40] = {};
        mem::Read((const void*)(uintptr_t)bhv, b, sizeof(b));
        if (ai) mem::Read((const void*)(uintptr_t)ai, a, sizeof(a));
        int k = 0;
        while (k < 24 && !(bs[k].used && bs[k].ent == g[i].ent)) ++k;
        if (k == 24) {
            k = 0; while (k < 24 && bs[k].used && nowUs - bs[k].seenUs < 30000000) ++k;
            if (k == 24) continue;
            bs[k].used = true; bs[k].ent = g[i].ent; memcpy(bs[k].b, b, sizeof(b)); memcpy(bs[k].a, a, sizeof(a)); bs[k].seenUs = nowUs;
            ++s_lines;
            LOGI("[Hire] body %p role %u class %04X alias %08X bhv %08X ai %08X at (%.1f, %.1f, %.1f) %.1f m host %llu us\n", g[i].ent, g[i].role, g[i].arch,
                 g[i].alias, bhv, ai, g[i].pos[0], g[i].pos[1], g[i].pos[2], sqrtf(Dist2(g[i].pos, me)), hostNow);
            continue;
        }
        BSnap& sn = bs[k];
        sn.seenUs = nowUs;
        int shown = 0;
        for (int o = 0; o < 0x40 && shown < 12; ++o) {
            if (b[o] != sn.b[o]) { ++shown; ++s_lines; LOGI("[Hire] body %p bhv +%03X %08X -> %08X alias %08X host %llu us\n", g[i].ent, o * 4, sn.b[o], b[o], g[i].alias, hostNow); }
            if (a[o] != sn.a[o]) { ++shown; ++s_lines; LOGI("[Hire] body %p ai +%03X %08X -> %08X alias %08X host %llu us\n", g[i].ent, o * 4, sn.a[o], a[o], g[i].alias, hostNow); }
        }
        memcpy(sn.b, b, sizeof(b)); memcpy(sn.a, a, sizeof(a));
    }
}

// [Coop] CivilianRelay, every bind period (250 ms): the host drops civilians that left the shared area; the guest hides
// its own civilians no host NetId took, inside the shared area, and shows them again outside it.
int g_civNoBody40 = 0;   // [Coop] CivKeepPaired stats: host civilians within 40 m of us with no body here (last CivTick)
void CivTick(uint64_t nowUs) {
    if (g_self == 0) {
        for (Entry& e : g_e) {
            if (!e.used || !e.civRole || e.alloc != g_self || !e.ent || !e.haveSnap) continue;
            if (civ::HostKeeps(e.snap.pos, g_remote, g_nRemote, (float)Cfg().civRadiusM + kCivKeepMarginM)) continue;
            net::Event ev; ev.type = wire::kGuardRemoved; ev.netId = e.id; ev.len = 0; net::PostEvent(net::kAllPeers, ev);
            Detach(e, "civilian left the shared area");
            Reset(e);
            ++s_civFar;
        }
        return;
    }
    float host[3];
    const bool hostKnown = net::PeerLive(0) && avatar::PeerPos(0, host);
    const float r = civ::kHideAroundHostM;   // the area where the host has bodies at all, not CivRadiusM (2026-12-13)
    float me[3];
    const bool meKnown = avatar::LocalPos(me);
    int theirs = 0;
    for (const Entry& e : g_e) if (e.used && e.civRole && e.alloc != g_self) ++theirs;
    {   // [Coop] CivKeepPaired: the paired replica bodies (kept from the crowd's despawn; counted by the observer either way)
        static void* s_paired[kMax];
        int np = 0, nb40 = 0;
        for (const Entry& e : g_e) {
            if (!e.used || !e.civRole || e.alloc == g_self) continue;
            if (e.ent && e.gen == tick::WorldGen()) { if (np < kMax) s_paired[np++] = e.ent; }
            else if (meKnown && e.haveRx && civ::Dist2(e.last.pos, me) < 40.0f * 40.0f) ++nb40;
        }
        sdk::crowd::keep::SetPaired(s_paired, np, tick::WorldGen());
        g_civNoBody40 = nb40;
    }
    const bool atCap = theirs >= Cfg().civMax;   // the host is at CivMax: our spare bodies are its unnamed ones
    int n = 0;   // shown again, or freed by the engine (its address may be reused)
    for (int i = 0; i < g_civHiddenN; ++i) {
        CivHidden& h = g_civHidden[i];
        if (h.gen != tick::WorldGen() || !sdk::entity::StillIs(h.handle, h.ent)) continue;
        float p[3];
        const bool havePos = sdk::entity::Position(h.ent, p);
        const bool nearMe = havePos && (!meKnown || civ::Dist2(p, me) < 20.0f * 20.0f);   // hysteresis under kHideMinFromMeM
        if (!Cfg().civHideSurplus || !havePos || atCap || nearMe || civ::GuestShows(hostKnown, hostKnown ? civ::Dist2(p, host) : 0.0f, r, kCivShowMarginM)) {
            if (CivSetHidden(h.ent, h.handle, 0)) { ++s_civShows; if (nearMe) ++s_civShowNearMe; }
            continue;
        }
        g_civHidden[n++] = h;
    }
    g_civHiddenN = n;
    if (!Cfg().civHideSurplus || !hostKnown) return;
    int hidesNow = 0;
    for (int j = 0; j < g_nLoose && hidesNow < kCivHidesPerTick; ++j) {
        const sdk::ai::Guard* g = ScanRow(g_loose[j].ent);
        if (!g || g->dead || !Relayed(g->role) || CivIsHidden(g->ent) || g_civHiddenN >= kCivHiddenMax) continue;
        if (!civ::GuestHides(nowUs - g_loose[j].firstUs, kCivHideGraceUs, true, civ::Dist2(g->pos, host), civ::kHideAroundHostM)) continue;
        if (!civ::GuestMayHide(theirs, Cfg().civMax, meKnown, meKnown ? civ::Dist2(g->pos, me) : 0.0f)) {
            if (theirs >= Cfg().civMax) ++s_civNoHideCap; else ++s_civNoHideNearMe;
            continue;
        }
        ++hidesNow;
        const uint32_t h = sdk::entity::HandleOf(g->ent);
        if (!CivSetHidden(g->ent, h, 1)) { ++s_civHideFail; continue; }
        g_civHidden[g_civHiddenN++] = CivHidden{ g->ent, h, tick::WorldGen() };
        ++s_civHides;
    }
}

// [Log] CivCensus (S-civ judge, tools/civ_judge.py): 5 Hz, host time.
void CivCensus(uint64_t nowUs) {
    static uint64_t s_last = 0; static uint32_t s_lines = 0;
    if (nowUs - s_last < 200000 || s_lines > 600000) return;   // 5 Hz (parity.md amendment 1: 1-2 Hz pairs too coarse)
    s_last = nowUs;
    const unsigned long long host = (unsigned long long)net::HostNowUs();
    float me[3] = {}, hp[3] = {};
    const bool haveMe = avatar::LocalPos(me);
    const bool haveHost = g_self != 0 && net::PeerLive(0) && avatar::PeerPos(0, hp);
    LOGI("[CivC] tick self %u me %d %.2f %.2f %.2f hostp %d %.2f %.2f %.2f host %llu us\n", g_self, haveMe ? 1 : 0, me[0], me[1], me[2], haveHost ? 1 : 0,
         hp[0], hp[1], hp[2], host);
    ++s_lines;
    for (const Entry& e : g_e) {
        if (!e.used || !e.civRole) continue;
        const bool body = e.ent && e.haveSnap && e.gen == tick::WorldGen();
        LOGI("[CivC] id %08X role %u %s body %d taken %d pos %.2f %.2f %.2f dead %u host %llu us upd %u hum %d\n", (uint32_t)e.id, (unsigned)e.civRole, RoleName(e.role), body ? 1 : 0, e.taken ? 1 : 0,
             body ? e.snap.pos[0] : 0.0f, body ? e.snap.pos[1] : 0.0f, body ? e.snap.pos[2] : 0.0f, body ? (unsigned)e.snap.dead : 0u, host,
             e.ownUpdates.load(std::memory_order_relaxed), e.human.load(std::memory_order_relaxed) ? 1 : 0);
        ++s_lines;
    }
    if (haveHost) {   // the guest's own civilians a player can see in the shared area: loose (no NetId) and not hidden
        int vis = 0, hid = 0;
        for (int j = 0; j < g_nLoose; ++j) {
            const sdk::ai::Guard* g = ScanRow(g_loose[j].ent);
            if (!g || g->dead || !Relayed(g->role) || civ::Dist2(g->pos, hp) > 30.0f * 30.0f) continue;
            if (CivIsHidden(g->ent)) ++hid; else ++vis;
        }
        LOGI("[CivC] loose visible %d hidden %d within 30 m of the host host %llu us\n", vis, hid, host);
        ++s_lines;
    }
}

// [Coop] CivLoadRadiusM: frame time, from this tick's own cadence (one tick per frame from the player's update).
float    g_frameMs[512]; uint32_t g_frameN = 0;
void FrameSample(uint64_t nowUs) {
    static uint64_t s_prev = 0;
    if (s_prev && nowUs > s_prev && nowUs - s_prev < 1000000) g_frameMs[g_frameN++ & 511u] = (float)(nowUs - s_prev) / 1000.0f;
    s_prev = nowUs;
}
void FrameStats(float& p50, float& p95, int& n) {
    n = (int)(g_frameN < 512u ? g_frameN : 512u);
    float v[512];
    memcpy(v, g_frameMs, sizeof(float) * (size_t)n);
    std::sort(v, v + n);
    p50 = n ? v[n / 2] : 0.0f; p95 = n ? v[(n * 95) / 100] : 0.0f;
}

void CivStats(uint64_t nowUs) {
    static uint64_t s_last = 0;
    if (nowUs - s_last < kStatsUs) return;
    s_last = nowUs;
    int ours = 0, theirs = 0, driven = 0, noBody = 0, animals = 0;
    for (const Entry& e : g_e) {
        if (!e.used || !e.civRole) continue;
        if (civ::IsAnimalRole(e.civRole)) ++animals;
        if (e.alloc == g_self) ++ours; else { ++theirs; if (!e.ent) ++noBody; else if (e.taken) ++driven; }
    }
    LOGI("[Stats] civ ours=%d theirs=%d (animals %d) driven=%d noBody=%d hidden=%d alloc=%u far=%u pairSame=%u pairAny=%u tx=%u held=%u hides=%u shows=%u hideFail=%u ~%u B/s\n",
         ours, theirs, animals, driven, noBody, g_civHiddenN, s_civAlloc, s_civFar, s_civPairSame, s_civPairAny, s_civTx, s_civHeld, s_civHides, s_civShows,
         s_civHideFail, civ::BytesPerSecond(ours, 10));
    {   // 2026-12-13 (CivRadiusM 400): what was sent, the tiers, why bodies were not hidden, and how far this copy has bodies
        static uint32_t s_lastTx = 0;
        const uint32_t bps = (s_civTx - s_lastTx) * (43u + 8u) / (uint32_t)(kStatsUs / 1000000);
        s_lastTx = s_civTx;
        float me[3]; int lane = 0;
        const float ext = avatar::LocalPos(me) ? sdk::ai::LaneExtent(Cfg().civilianRelay != 0, Cfg().animalRelay != 0, me, &lane) : -1.0f;
        if (g_self != 0) {
            const sdk::crowd::keep::Stats k = sdk::crowd::keep::Get();
            LOGI("[Stats] civ keep: CivKeepPaired %d crowd despawns %u, of paired bodies %u; kept %u (now %u) noSeam %u restored %u restoreSkipped %u vtCopies %u; noBody within 40 m %d\n",
                 Cfg().civKeepPaired, k.despawns, k.lostPaired, k.kept, k.keptNow, k.noSeam, k.restored, k.restoreSkipped, k.vtCopies, g_civNoBody40);
        }
        if (Cfg().civLoadRadiusM > 0 || Cfg().civLoadKeepM > 0) {
            float p50, p95; int fn; FrameStats(p50, p95, fn);
            const sdk::crowd::load::Seen sn = sdk::crowd::load::Last();
            LOGI("[Stats] civ2 load: outer %.0f -> %.0f m keep %.0f -> %.0f m (getter calls %u) frame ms p50 %.1f p95 %.1f (n %d)\n",
                 sn.outerOrig, sn.outerNow, sn.innerOrig, sn.innerNow, sn.calls, p50, p95, fn);
        }
        LOGI("[Stats] civ2 sent %u B/s near/mid/far %u/%u/%u allocBurst=%u noHideCap=%u noHideNearMe=%u showNearMe=%u range: %d bodies loaded, farthest %.0f m (CivRadiusM %d, CivMax %d)\n",
             bps, s_civTxNear, s_civTxMid, s_civTxFar, s_civAllocBurst, s_civNoHideCap, s_civNoHideNearMe, s_civShowNearMe, lane, ext, Cfg().civRadiusM, Cfg().civMax);
    }
    if (Cfg().animalRelay) {   // read-only: tells "no animal near" from "the scan drops animals" (S-civ -Animals, 2026-12-13)
        uint32_t st[7]; sdk::ai::AnimalScanStages(st);
        float me[3] = {}, nearest = -1.0f, at[3] = {};
        const int all = avatar::LocalPos(me) ? sdk::ai::CountRole(19, me, &nearest, at) : sdk::ai::CountRole(19, nullptr, nullptr);
        LOGI("[Stats] animal world role19=%d nearest=%.0f m at %.1f %.1f %.1f updates=%u scan inRange=%u comps=%u skel=%u bhv=%u ai=%u named=%u bhvAnimalOtherRole=%u\n",
             all, nearest, at[0], at[1], at[2], tick::AnimalUpdates(), st[0], st[1], st[2], st[3], st[4], st[5], st[6]);
    }
}

void Tick(void*, uint64_t nowUs) {
    CheckGen();
    if (Cfg().civLoadRadiusM > 0 || Cfg().civLoadKeepM > 0) FrameSample(nowUs);
    if (Cfg().logCrowd) CrowdTick(nowUs);
    if (Cfg().logHire) HireTick(nowUs);
    sdk::spawn::keys::Drain();
    if (Cfg().replicaSpawn) { sdk::spawn::Tick(nowUs); AttachBuilt(); }
    if (g_self != own::kNone) CombatTick();   // the hit count runs in both arms (the S-combat-own control); engagement only with OwnCombat
    if (Cfg().ownNear || Cfg().logDetect) DetectTick();
    if (Cfg().logDetect) SightTick(sdk::world::LocalPlayerEntity());
    if (Cfg().assassinPair || Cfg().logDetect) AssassinTick();
    Peers();
    if (g_civHiddenN && (!CivOn() || g_self == own::kNone || net::LivePeers() == 0)) CivShowAll();   // CivilianRelay: nothing stays hidden
    if (g_self == own::kNone || net::LivePeers() == 0) return;
    if (nowUs - g_lastScanUs >= kScanUs) {
        g_lastScanUs = nowUs;
        ++g_scanNo;
        Scan(nowUs);
        Stream();
        if (Cfg().ownCombat) Track();
    }
    if (nowUs - g_lastBindUs >= kBindUs) { g_lastBindUs = nowUs; Pair(nowUs); if (CivOn()) CivTick(nowUs); }
    if (CivOn()) { CivStats(nowUs); if (Cfg().logCivCensus) CivCensus(nowUs); }
    GraceUnloads(nowUs);
    if (Cfg().hiredSync || CivOn()) {
        for (Entry& e : g_e) {   // removed by their announcer: dropped once our body is back with its AI (OwnUpdate released it)
            if (!e.used || !e.dropAtUs || (e.taken && nowUs < e.dropAtUs)) continue;
            if (e.taken) ++s_hireDropLate;
            ++s_hireDrop;
            if (s_hireLines < 400) { ++s_hireLines; LOGI("%s %08X removed by peer %u: body %p %s host %llu us\n", e.civRole ? "[Civ]" : "[Hire]", e.id, e.alloc, e.ent, e.taken ? "still taken after 1.5 s" : "released to its AI", (unsigned long long)net::HostNowUs()); }
            if (e.ent) { if (e.hireRole) MarkReleased(e.ent); Detach(e, "removed by its announcer"); }
            Reset(e);
        }
    }
    if (Cfg().hiredSync) {
        static uint64_t s_hireStatsUs = 0;
        if (nowUs - s_hireStatsUs >= kStatsUs) {
            s_hireStatsUs = nowUs;
            int ours = 0, theirs = 0, driven = 0;
            for (const Entry& e : g_e) if (e.used && e.hireRole) { if (e.alloc == g_self) ++ours; else { ++theirs; if (e.ent && e.taken) ++driven; } }
            LOGI("[Stats] hire spots=%d memo=%d ours=%d theirs=%d driven=%d alloc=%u back=%u behind=%u paired=%u drop=%u late=%u held=%u\n", g_nSpot, g_nMemo, ours, theirs, driven,
                 s_hireAlloc, s_hireBack, s_hireBehind, s_hirePaired, s_hireDrop, s_hireDropLate, s_hireHeld);
        }
    }
    g_table.Tick(net::HostNowUs());
    SyncRoles();
    PublishPlans(net::HostNowUs());
    if (Cfg().logDeck) DeckCensus(clock::NowUs());
    PublishSvcMap();
    if (Cfg().replicaBlind) PublishBlind();
    LogStats(nowUs);
}

}  // namespace

uint32_t NetIdOf(void* ent, bool* owner) {
    Entry* e = ent ? ByEnt(ent) : nullptr;
    if (owner) *owner = e && e->role == own::Role::Owner;
    return e ? e->id : 0u;
}

void* BodyOf(uint32_t netId) {
    // review 2026-12-05 (S1): a body from before a reload (or one the engine already took) is no body
    Entry* e = netId ? ById(netId) : nullptr;
    if (!e || !e->ent || e->gen != tick::WorldGen() || !sdk::entity::Alive(e->ent)) return nullptr;
    return e->ent;
}

void Init() {
    if (Cfg().guards != 2) return;
    if (!Cfg().guardKeyBind) { LOGE("[Own] Guards=2 needs GuardKeyBind=1 (spawn keys): owned guards off\n"); return; }
    if (!sdk::spawn::keys::Install()) { LOGE("[Own] spawn-key hooks refused: owned guards off\n"); return; }
    g_tablePtr = &g_table;
    { own::Policy pol; pol.nearOn = Cfg().ownNear != 0; g_table.SetPolicy(pol); }   // R-own-3b (phase 3D)
    if (Cfg().replicaBlind) {   // before the observers: the chooser decides, they see its answer
        if (Cfg().combat) LOGW("[Own] ReplicaBlind off: [Coop] Combat=1 owns the sight chooser\n");
        else if (sdk::combat::stim::InstallSight(&BlindChoose)) LOGI("[Own] ReplicaBlind on: replica bodies see no player\n");
        else LOGE("[Own] ReplicaBlind: sight hooks refused (a call site differs)\n");
    }
    if (Cfg().ownNear || Cfg().logDetect) {   // observe-only: the engine's own player stays the answer unless [Coop] Combat=1 chooses
        sdk::combat::stim::SetDetectObserver(&OnDetect);
        if (Cfg().logDetect) sdk::combat::stim::SetRetargetObserver(&OnRetarget);
        if (!sdk::combat::stim::InstallSight(nullptr)) LOGE("[Own] sight hooks refused (a call site differs): no detection starts seen, no OwnNear latch\n");
    }
    net::OnRecordKind(wire::kGuard, &OnGuard);
    net::OnEventType(wire::kGuardSpawned, &OnSpawned);
    net::OnEventType(wire::kGuardRemoved, &OnRemoved);
    for (uint16_t t = wire::kOwnAnnounce; t <= wire::kOwnOutcome; ++t) net::OnEventType(t, &OnOwnEvent);
    net::OnEventType(wire::kOwnHello, &OnHello);   // OnHello drops it unless [Coop] OwnJoinResync
    if (!sdk::ai::InstallLifeHook(&LifeFilter)) LOGE("[Own] SetLife hook refused: hits on replicas stay local\n");
    if (Cfg().replicaDieHold) {
        if (Cfg().replicaDie != 2) LOGI("[Own] ReplicaDieHold=1 needs ReplicaDie=2: no dead hold\n");
        else if (sdk::ai::InstallActionHold()) LOGI("[Own] ReplicaDieHold on: engine action requests on dead replicas are refused (0x0065DCB0 / 0x0065DC80)\n");
        else LOGE("[Own] ReplicaDieHold: action request hooks refused (bytes differ / overlap): dead replicas may stand up\n");
    }
    if (Cfg().replicaDieContext) {
        if (Cfg().replicaDie != 2) LOGI("[Own] ReplicaDieContext=1 needs ReplicaDie=2: no Dead context switch\n");
        else LOGI("[Own] ReplicaDieContext on: dead replicas get the engine's Ground -> Dead switch, Dead state 2 (AI-context calls: Kamzik's AC4BFCommunityPatches)\n");
    }
    if (Cfg().coordGate) {
        if (sdk::combat::coordgate::Install()) LOGI("[Own] coordinator gate on (crash 0x009FF6B0: deaths / takes wait for AI coordinator updates)\n");
        else LOGE("[Own] coordinator gate refused (0x0059BD50 / 0x0059BCA0 differ): deaths / takes run ungated\n");
    }
    if (Cfg().replicaSpawn && !sdk::spawn::Install()) LOGE("[Own] spawnlib hooks refused: no replica spawns\n");
    if (!sdk::combat::fight::InstallHitWatch()) LOGE("[Own] hit watch not installed: S-combat-own cannot count hits\n");
    else if (Cfg().deadListenerGuard) {
        sdk::combat::fight::SetDeadReceiverGuard(true);
        LOGI("[Own] dead listener guard on (0x0064A080 skips a freed receiver: crash 0x00519E66)\n");
    }
    if (Cfg().assassinPair || Cfg().logDetect) {   // 3E: the watch is observe-only; the pair needs it
        if (!sdk::combat::assassin::InstallWatch()) LOGE("[Own] assassination watch refused (0x01411E80 differs): no AssassinPair\n");
        net::OnEventType(wire::kAssassin, &OnAssassin);
        if (Cfg().assassinPair) avatar::SetPuppetHook(&PairPuppetHook);
    }
    if (CivOn()) sdk::crowd::keep::Install(Cfg().civKeepPaired != 0);   // [Coop] CivKeepPaired + the crowd-despawn observer
    if (Cfg().civLoadRadiusM > 0 || Cfg().civLoadKeepM > 0)   // [Coop] CivLoadRadiusM / CivLoadKeepM: the crowd's own radii
        sdk::crowd::load::Install((float)Cfg().civLoadRadiusM, (float)Cfg().civLoadKeepM);
    if (Cfg().animalRelay) {   // [Coop] AnimalRelay: BhvAnimal bodies and AnimalActor updates
        sdk::ai::SetAnimalBodies(true);
        tick::SetAnimalPre(&AnimalBind);
        if (tick::InstallAnimalUpdate()) LOGI("[Own] AnimalRelay on: AnimalActor updates run the replica drive (0x0272CB28)\n");
        else LOGE("[Own] AnimalRelay: AnimalActor update slot refused (0x0272CB28 differs): animal replicas are not driven\n");
    }
    if (CivOn()) LOGI("[Own] CivilianRelay %d AnimalRelay %d: CivRadiusM %d, CivMax %d, CivHideSurplus %d\n", Cfg().civilianRelay, Cfg().animalRelay,
                      Cfg().civRadiusM, Cfg().civMax, Cfg().civHideSurplus);
    tick::Register("owned", 250, &Tick);
    tick::RegisterOwnUpdate("owned-body", &OwnUpdate);
    LOGI("[Own] on (claim 50 m, release 57 m, SyncRadiusM %d, GuardDelayMs %d, near %s)\n", Cfg().syncRadiusM, Cfg().guardDelayMs,
         Cfg().ownNear ? "30 m / 5 m gap / 1 s / tenure 5 s" : "off");
}

}  // namespace v2::owned

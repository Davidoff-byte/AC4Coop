#pragma once
// Engine layer: the remote player's body (docs/v2/design/phase2-foot.md). A port of v1 Phase1::TrySpawnPuppet
// (src/phase1.cpp:721-857 at v1-final), DespawnPuppetDeferred (3748-3766), GuardPoi::LeaveFightBeforeDespawn
// (guard_poi.cpp:509-528) and the GetUnusedPadID guard (phase1.cpp:19418-19461). Game tick only (R1), no SEH around
// the engine calls (R2): a fault here crashes the game and crash_ctx records it (the v1 fault was swallowed and never
// diagnosed, docs/evidence/puppet-spawn-fault-2026-11-22.md).
// Engine calls (decomp/units.json): LoadingManager::IsLoading 00A26F70, DuplicationManager::Begin 00A2D5A0 / End
// 00A2F320, RowSelector::Duplicate 007A3BD0, EntityBuilder::BuildEntityWithSelector 005FAC00, World::AddEntity 0070E860,
// World::RemoveEntity 0070E880, FightManager RemoveFighter 0161F420; hook PlayerPadManager::GetUnusedPadID 00744CF0.
#include "avatar.h"
#include "HookMath.h"

#include <cstdint>

namespace v2::engine::puppet {

enum class Fail : uint8_t { None, NoWorld, NoPlayer, WhiteRoom, Loading, NoBuilder, NoSelector, DupFailed, BuildFailed, Busy };
const char* FailName(Fail f);

bool  InstallPadGuard();                                      // init: hook GetUnusedPadID
// [Coop] PuppetLook: the partner's own body choice. keys: the group-tag keys of its cached selector [0x04DEEF90];
// builderId: its cached EntityBuilder's object id ([0x04DEEF94] handle container +0xC). mode 1: keys only (our builder),
// 2: also its builder when that is loaded here, 3: also asks the loading thread for it (UNVERIFIED live).
struct Look { int n = -1; uint32_t keys[52] = {}; uint64_t builderId = 0; int mode = 0;
              int nw = 0; uint8_t wtype[8] = {}; uint64_t wmesh[8] = {};   // [Coop] PuppetWeapons: worn type -> Visual mesh id
              uint64_t witem[8] = {}; };   // [Coop] PuppetWeaponItems: worn type -> WeaponComponent ItemSettings id (+0x38)
// [Coop] PuppetLook / PuppetWeapons: a resource by object id, through a reference of our own (taken once, kept for the
// session; up to 32 ids). Returns the field that holds our handle container when its object is loaded with vtable `vt`,
// else null (vt 0: any object; such an id is never asked for); `ask` queues one load (sub_A2A6C0, the engine's player-load call) for an id not loaded. Game tick only.
void* const* HeldResource(uint64_t id, uint32_t vt, bool ask, bool* asked = nullptr);
// [Coop] PuppetLook fast path: is the partner's outfit builder id loaded here (1), or not yet (0)? Each call advances the
// same per-id steps as Build (our reference, then one load ask when `ask`), so calling it every tick after a look record
// arrives asks within 2 frames instead of at the next two 15 s rebuilds. Game tick only.
int BuilderReady(uint64_t id, bool ask);
// [Coop] PuppetWeaponLoad: a weapon template entity by id (engine/itemtable LoadIdOf). First call takes our reference
// (never released); a later call queues ONE load with the game's sub_12FA080 arguments (sub_A2A6C0 ..., 0, 1, 0; our slot,
// no callback), rate-limited (5 s apart, 8 per session); then reports the object once it is in our slot. Game tick only.
struct WeaponLoad { enum State { None, NoSlot, RefTaken, Limited, Asked, Waiting, Loaded } state = None; void* obj = nullptr; uint32_t vt = 0; };
WeaponLoad AskWeaponEntity(uint64_t id, uint64_t nowUs);
const char* WeaponLoadName(int s);
struct LookUsed { bool keys = false, builder = false; int missed = 0; bool loadAsked = false; };
void* Build(Fail& why, const Look* look = nullptr, LookUsed* used = nullptr);   // a body from the player's cached builder + selector
int   OwnLook(Look* out);
uint64_t OwnBuilderId();                                     // the cached player builder's object id (0: none); pure reads                                     // game tick: our own keys and builder id (-1: no selector yet)
bool  AddToWorld(void* ent, const float pos[3]);              // pad-guard marker, World::AddEntity, place at pos
void  Remove(void* ent);                                      // RemoveFighter when it is a fighter, World::RemoveEntity
void* HumanOf(void* ent);                                     // AIEntityHelper::GetHuman 013905A0
int   DupDepth();                                             // this thread's duplication depth (-1 none, -2 unreadable)
int   LastGuardPad();                                         // the pad slot the guard last forced (-1 none)
uint32_t GuardCalls();

// The drive (v1 ApplyRemoteState at carry = 2, phase1.cpp:3368-3607, and PuppetActionBlock 3035-3232), all on the
// puppet's own Human update (R8: one writer; v1 wrote the matrix from two threads). Engine calls:
// Entity::SetGlobalMatrixInternal 00528200 (updatePhysics on: v1 PuppetUpdatePhysics=1, brain-s0:832-886 PASS),
// Entity::GetBehaviorComponent 005220D0 + Component::SetEnabled 007130C0, Human::GetCharacterComponent 005FC130,
// collision filter setter 00636480 (layer 0x28 Disabled), ActivateCharacterActionSet 00651840, SetTargetAction
// 006625D0, SetCurrentActionRatio 00652640, SetBlendFactorPersistence 00652D60, SetBlendFactor 00652B10,
// SetTimeScalePersistence 00652A40, SetTimeScale 006528B0, GetCurrentAction 00666C80, the controller 00666BB0.
struct DriveState {
    // Fight mode (phase 3c, set by the owner of this state before Drive): the puppet's own fight state machine animates
    // it, so the behaviour is on and the action copy pauses; the matrix is still ours. v1 ran its ground puppet the same
    // way (behaviour enabled when "the FSM should own the puppet", phase1.cpp:3462-3490) and paused the action copy while
    // the puppet fought (s7-fight-intents). UNVERIFIED in v2: that guards engage a puppet in this mode (S-combat).
    bool     fight = false;
    bool     lastFight = false;   // fight as of the last Drive (a change starts the 4 quiet frames)
    uint32_t bhvToggles = 0, fightToggles = 0, fightFrames = 0;
    void*    bhv = nullptr;        // the behaviour component last toggled (read-only diagnostics: its flags at +4)
    int      bhvState = -1;       // behaviour component: -1 unknown, 0 off (we own the body), 1 on (fight mode)
    int      switchCd = 0;        // frames without action writes after the toggle (v1 g_switchCd = 4)
    bool     casDone = false;     // the local player's CharacterActionSet given to the puppet once
    bool     collisionDone = false;
    // S-sea-defaults run 4 (crash 0x00520FFC): the body's component list (entity +0x60, read by the component lookup
    // sub_520F80 at 0x00520FD3 inside SetGlobalMatrixInternal) was null on a body 2 km away; Drive then skips the body and
    // counts it here, and sync/avatar forgets it without another engine call
    uint32_t noComponents = 0;
    uint32_t lastAlias = 0;       // the alias last targeted (v1 g_lastActionAlias)
    int      blendFixWait = 0;    // frames left to apply the blend-in fix (v1 10)
    avatar::Anim fix{};           // the blend-in descriptor to apply
    uint32_t applies = 0, aliasSet = 0, blendFixes = 0, keyRejects = 0;
    // [Coop] PuppetRetarget (S-anim 2026-12-14: the owner went 0374405A -> 6E447019, the target was set once, the engine
    // kept looping 0374405A for 4+ s and nothing re-issued it): re-issue the peer's action every N frames while the
    // puppet plays something else. Set by the owner of this state before Drive; 0 = off.
    int      retargetFrames = 0;
    int      retargetCd = 0;
    uint32_t retargets = 0, retargetTook = 0;
    // v1 ActMatchNote (phase1.cpp:3239-3283): per peer context, frames where the puppet's layer-0 action equals the
    // alias we were given (rxZero = frames with no alias to match). Read and reset by the tick every 5 s.
    // kept: at the start of an apply, the puppet still plays the alias we targeted last time (the engine kept it for a
    // frame): stricter than match, which reads right after our own SetTargetAction.
    // rxNone (2026-12-09, reported only, still scored): frames whose given action has no alias (0xFFFFFFFF at +8; the
    // end of a boarding: E4 run 1 guest, the 3.3 % window), which no alias lookup can play.
    struct Match { uint32_t frames, match, rxZero, kept, keptScored, rxNone; };
    Match    match[32] = {};
    float    actual[3] = {};      // the puppet entity's position after the last apply
    // NavTick ([Coop] PuppetNav)
    void*    navSvc = nullptr;    // the CSrvNavigation started (once per service)
    uint32_t navStarts = 0, navTicks = 0, navSkips = 0;
    // [Coop] NavReplica (movement SDK phase 4 PoC, docs/v2/design/nav-replica.md): on the ground (ctx 4) the body walks
    // itself through engine/movesdk NavigateTo; set by the owner before Drive.
    bool     navReplica = false;
    // What the puppet's primary layer plays at the start of this Drive (read on its own update, for [Pose] pup cur= / cr=:
    // tools/anim_identity.py compares them with the owner's [Pose] self alias / ratio).
    uint32_t curAlias = 0;
    float    curRatio = -1.0f;
    struct NavRep {
        bool     on = false;          // the nav drive owned the last frame
        float    lastT[3] = {};       // the peer target of the last frame (velocity estimate)
        float    lastA[3] = {};       // our body's position of the last frame (own speed)
        float    vel[2] = {};         // smoothed peer planar velocity, m/s
        float    ownSpd = 0;          // smoothed own planar speed, m/s
        uint64_t lastMs = 0;
        float    sent[3] = {};        // goal of the last NavigateTo
        int      sentSpeed = 0;
        uint64_t sentMs = 0;
        float    err = 0;             // last planar error, m
        float    blendM = 0;          // metres moved by blend writes (not by the engine), for the judge
        int      speed = 0;           // last speed class
        uint32_t frames = 0, calls = 0, snaps = 0, blends = 0, skips = 0, notReady = 0, entries = 0;
    } nav;
    // [Coop] PuppetOverlay (bugs 2 and 7): the peer's layer-1 overlay (Anim::ovAlias) on the puppet's (1, 1) controller,
    // and every layer-1 controller stopped (sub_4C7700, the engine's per-controller stop) when the peer's layer 1 is idle.
    bool     overlay = false;     // set by the owner of this state before Drive
    bool     stale = false;       // set by the owner before Drive: no pose from the peer for >= 400 ms; [ActMatch] skips the frame
                                  // (E4 run 1 host: 1317 frames after the guest crashed scored 1 match, ctx 10 live 89.4 % read 58.7 %)
    uint32_t ovLast = 0;          // the overlay alias last targeted
    int      ovStopCd = 0;        // frames until the next stop attempt while the puppet's layer 1 still plays
    uint32_t ovSets = 0, ovWhole = 0, ovKeyRejects = 0, ovStops = 0, ovStopCtrls = 0, ovBlendWrites = 0;
    // One record per peer overlay release (S-aim run 2, OV2 (b) 6 of 8: why does the puppet's (1, 1) stay busy > 0.6 s?).
    // Filled in Overlay from the frame the peer's overlay goes to 0; done when (1, 1) reads empty (0), the overlay comes back
    // (2) or after 180 frames (1). The owner logs and clears `ready` ([Aim] ovrel).
    struct OvRel {
        bool     active, ready;
        int      outcome;          // 0 empty, 1 still playing after 180 frames, 2 the peer's overlay came back first
        uint32_t frames, stops, ctrls, blocked, blockAlias, blockLayer, cur, wasAlias;
        uint64_t startMs, ms;
    } ovRel = {};
    uint32_t ovPrev = 0;          // last frame's Anim::ovAlias
    uint32_t allBlendAlias = 0, allBlendWrites = 0;   // the primary's blend factors on every controller playing it
};
void Drive(void* ent, void* human, HookMath::Transform& m, const avatar::Anim& a, int ctx, DriveState& st);
// Diagnostics ([Aim] pup): blend factors 0..3 of controller (channel, layer) and its current alias (0 = none). Puppet update.
void BlendsOf(void* human, int channel, int layer, float out[4], uint32_t* alias);

// v1 PuppetNavService (src/puppet_stim.cpp:248-310; F7 root cause, ops/evidence/guard-ai/combat-nav.md): with the
// behaviour off the puppet's CSrvNavigation (*(*(entity+0xE8)+0x94), vt 0x026F4B70) never starts, and every guard
// reachability test reads it, so guards pick "intercept, no goal" instead of attacking. On the puppet's own update:
// start it once with sub_A011D0 (statechart start, thiscall, plain retn; IDA 2026-11-29) when +0xA == 0 and +0x88 is
// null, then sub_179CDF0 (vt slot 45 UpdateNavLocation, thiscall, plain retn) each update, skipped while
// [[[svc+0x84]+4]+0x40] is null (v1 run 33576 crashed there). Returns 1 updated, 0 skipped, -1 no such service.
// UNVERIFIED (as v1): that the started service's idle state never moves the puppet by itself (we write its matrix).
int  NavTick(void* ent, DriveState& st);

}  // namespace v2::engine::puppet

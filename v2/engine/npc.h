#pragma once
// Engine layer: NPC bodies for the guard lane (docs/v2/design/phase3-combat.md 3a). Ports of v1 CaptureGuards'
// selection (src/phase1.cpp:7907-8106), EmitGuardEntity's reads (7699-7780), FindHealthInAI (15194-15205),
// EntityKindRole (7037-7068) and the guest takeover (13963-13975) / drive (OwnDrain 13162-13362).
// Engine calls (decomp/units.json): AIEntityHelper::GetEntityAI 006F5F70, AIEntityHelper::GetHuman 013905A0,
// combat is-alive 0133F550, Human::GetActionComponent 005FC110, GetCurrentAction 00666C80, GetCurrentActionRatio
// 00667170, SetTargetAction 006625D0, Component::SetEnabled 007130C0, Human::GetCharacterComponent 005FC130,
// Entity::SetGlobalMatrixInternal 00528200. Raw reads through mem::Read. Game tick (scan, bodies) and the body's own
// update (take, release, drive) only.
#include "HookMath.h"

#include <cstdint>

namespace v2::engine::npc {

struct Guard {
    void*    ent;
    uint64_t objId;              // HandleContainer +0x0C (the engine's id; minted ones read 0xF000xxxx)
    uint16_t arch;               // BhvGenericNPC +0x14 & 0xFFFF: a class match only (v1: "proven unstable" as an id)
    uint8_t  kind, role;         // entity +0x9C: kind = & 7, role = >> 3 & 0x3F
    float    pos[3], quat[4];
    uint16_t hp, maxHp;          // CSrvNPCHealth +0x5C / +0x5E
    uint8_t  dead;               // health +0x60 & 0x01000000, or the combat is-alive test says no
    uint8_t  stage;              // HumanGroundStage (4 = fight, 1 = navigation)
    uint32_t alias;              // current action (layer 0): alias, body-part channel, layer, phase
    uint16_t channel;
    int8_t   layer;
    float    ratio;
};

struct Body { void* ent; uint16_t arch; float pos[3]; };

bool IsFighterRole(int role);   // v1 IsFighterRole: 1,3,5,6,15,16,17,23,25,28
// Host: every BhvGenericNPC human with an AI health service within radius of any centre (fighters only when asked).
int  Scan(const float (*centers)[3], int nCenters, float radius, bool fightersOnly, Guard* out, int cap, bool courtesans = false,
          bool civilians = false, bool animals = false);   // animals: role 19 bodies with BhvAnimal (needs SetAnimalBodies)
void AnimalScanStages(uint32_t out[7]);
float LaneExtent(bool civilians, bool animals, const float c[3], int* count);   // farthest relayed-lane body from c (m), -1 none
int  CountRole(int role, const float c[3], float* nearestM, float* nearestPos = nullptr);   // every world entity with +0x9C role == role; nearest to c (m)   // AnimalRelay diagnostics: cumulative Scan stage counts (npc.cpp g_aStage)
void SetAnimalBodies(bool on);   // [Coop] AnimalRelay: BhvAnimal counts as the behaviour component (Scan, Take, Release, ArchOf)   // courtesans: role 4 counts as a fighter; civilians: sync/civ_policy.h IsCivilianRole counts too ([Coop] CivilianRelay)
// Guest: candidate bodies (BhvGenericNPC with a skeleton) within radius of a point.
int  Bodies(const float center[3], float radius, Body* out, int cap);
void* HumanOf(void* ent);
// The BhvGenericNPC component and its +0x1C EntityAI (pure reads); false when the entity has no BhvGenericNPC.
bool BhvAi(void* ent, uint32_t& bhv, uint32_t& ai);
// Body identity across the engine freeing it (S-combat run 14, Havana: a guest copy's body went away under us and the
// next drive faulted in SetGlobalMatrixInternal). The entity's own handle (+0xC8, the container fight.cpp OwnHandle reads)
// decodes to the entity while it lives; the engine's destroy clears that (Scimitar HandleContainer). Pure reads, any
// thread. HandleOf: 0 when the handle does not decode back to ent.
uint32_t HandleOf(void* ent);
bool     StillIs(uint32_t handle, void* ent);
// Pure reads: the entity's own handle still decodes to it and its component list (+0x60, the list the component lookup
// sub_520F80 reads at 0x00520FD3) is set. Crashes 0x00520FFC / 0x0052111C (S-sea-defaults runs 4, 5): engine calls on a
// body or ship whose component list the engine had already cleared (far deactivation, a sunk ship's teardown).
bool     Alive(void* ent);
// The fight archetype, FightDataItem +0x3C (FSRFighterType; strings sub_1406B70): 0 Any, 1 AnyMelee (unset), 2 Militia,
// 3 Leader, 4 Elite, 5 Agile, 6 Seeker, 7 Brute, 8 Swissguard, 9 Crossbowman, 10 Gunman, 11 Wolfman; < 0 unreadable.
// Chain (SP 1.05, static): BhvGenericNPC (vt 0x026E34D8) +0x1C EntityAI -> +0x5C items / u16 +0x62 -> the item with vt
// 0x02695368 -> +0x3C. Set at build (ctor 0, clone sub_10AEFC0, build-table setter sub_1372AB0); UNVERIFIED stable for life.
// Pure reads. Bug 4 (2026-12-05): an agile replica for a regular guard.
int FighterType(void* ent);
uint16_t ArchOf(void* ent);                                 // BhvGenericNPC +0x14 & 0xFFFF, 0 = none (pure reads)
// A guard's awareness markers (v1 guardwatch, X2 round 3 2026-11-10, measured not decoded): BhvGenericNPC u16 +0x7C
// (4 calm; 12 after a detection from range, 8 for a close detection or a fight; latched) and u16 +0x7E (a pulse, 10 only
// at a detection), and the reaction-stack top *(bhv+0x1C)+0xA0 (0 calm, 14 in a conflict; 0xFFFFFFFF unreadable).
struct Aware { uint16_t s7c = 0, s7e = 0; uint32_t react = 0xFFFFFFFFu; };
bool AwarenessOf(void* ent, Aware& out);                    // pure reads; false = no BhvGenericNPC
bool  Position(void* ent, float out[3]);                     // the entity matrix translation (raw read)
bool  Facing(void* ent, float out[2]);                       // matrix row 1 x, y (the facing; pilot teleport) (raw read)

// On the body's own update only.
bool  Take(void* ent);                                         // behaviour off, m_DriveEntity off (true when done)
void  Release(void* ent);                                      // behaviour on, m_DriveEntity on
void  Drive(void* ent, HookMath::Transform& m, bool physics);  // SetGlobalMatrixInternal
bool  PlayAlias(void* human, uint32_t alias, uint16_t channel, int8_t layer, float ratio);   // false: already current / bad key
uint32_t CurrentAlias(void* human);
float    CurrentRatio(void* human);    // layer-0 playback phase (GetCurrentActionRatio 0x00667170), -1 when unreadable
void     Freeze(void* human);          // layer-0 time scale 0, persistence ALWAYS (0x6528B0 / 0x652A40): the pose holds
void     SetRatio(void* human, float ratio);   // the primary layer's current action jumps to ratio (game tick)

// Health and kills (phase 3b). Engine calls: CSrvNPCHealth::SetLife 019FB4C0 (hooked on the guest: the filter decides,
// on any thread, whether a SetLife that is not ours is blocked), combat is-alive service 010EF8C0, collision filter
// 00636480, SetTargetAction 006625D0 (death clip 1818493434, recorded from a real kill in v1).
using LifeFilter = bool (*)(uint32_t svc, int newLife);   // true = block (the change is not applied); any thread
bool     InstallLifeHook(LifeFilter filter);
uint32_t HealthService(void* ent);
// The local player's CSrvPlayerHealth (vtable 0x0269BBF8; IDA 2026-12-07: its SetLife, slot 16 = 0x0115ACC0, reads life
// int16 +0x5C through 0x01BFF520 and max int16 +0x5E through 0x01BFF530, as CSrvNPCHealth: Life()/MaxLife() apply). 0 = none.
uint32_t PlayerHealthService(void* ent);
int      Life(uint32_t svc);                               // signed: 0xFFFF reads -1 (dead)
int      MaxLife(uint32_t svc);
bool     SetLifeOwned(uint32_t svc, int value);            // our own change: passes the hook
void     SetLifeLikeCombat(uint32_t svc, int value);       // DevTools lifehit: unmarked, as combat calls it
bool     Kill(void* ent, bool playClip);                   // v1 KillGuardEntityInner; true when the engine reads it dead
// [Coop] ReplicaDie (bug 1, 2026-12-05): the engine's own Ground -> Dead switch for a body Kill left in the Ground context
// (the owner's report: killed replicas stand up ~2 s later; the Ground chart picks stand/idle actions after the clip).
// IDA 2026-12-05: Human::QueryInterface 0x0169A120 (thiscall(human, id); 99 = the Die interface, null outside Ground);
// CanDie 0x01D281B0 (thiscall(iface, 0), retn 4, true when sub_1D03E50 answers 2); Die 0x01D7A930 (thiscall(iface, a2, a3),
// retn 8: sub_1D6FBA0 -> transition 14 -> sub_1B256F0 -> Dead context (ActorContextID 19, vt 0x026E92A0) state 3
// sub_13B5C30: its own death action on layer 3, ragdoll, IActorDeath, collision filter 7; the Dead chart has no exit).
// On the body's own update. 1 = Die ran, 0 = Die returned 0, -1 no interface (not Ground), -2 CanDie refused, -3 no Human.
int      Die(void* ent);

// [Coop] ReplicaDieContext (dead guards standing, 2026-12-13; docs/v2/evidence/dead-guards-2026-12-13.md "AI contexts").
// The engine's own Ground -> Dead context switch (the Die sequence of sub_1D6FBA0: ExitCurrentContext, Ground teardown,
// EnterContext(19); Kamzik's AC4BFCommunityPatches names 0x0052DFF0 / 0x0052C330), with the Dead chart's entry parameter 0:
// Dead state 2 (no action request, no ragdoll, no per-frame work) instead of ReplicaDie=1's state 3 (its own death action;
// T-pose in play54). The Ground chart, whose state 115 re-requested the idle, is gone afterwards. On the body's own update,
// under the coordinator gate. Returns deadctx::Rc (1 entered; <= 0 see deadctx.h; nothing changed when < 0, except that
// CanDie may have added 14 to the chart's requested set, which the engine's own CanDie does every time it is asked).
// 2026-12-14: CanDie (0x01D281B0) runs first, as in the engine: it is what requests transition 14 (rc -5 before).
// ctxId (optional): the main track's context id (GetCurrentContextID), afterwards when it ran, else at the read.
int      DeadContext(void* ent, int* ctxId = nullptr);

// [Coop] ReplicaDieHold (dead guards standing, 2026-12-13; docs/v2/evidence/dead-guards-2026-12-13.md). A taken body
// (BhvGenericNPC off) still runs its Human update (sub_16FA7D0), whose Ground chart re-requests the idle 0x5BE5AA3E
// through ActionComponent::SetTargetAction 0x006625D0. Every engine action request funnels through 0x0065DCB0 (alias;
// callers 0x00662210 / 0x006623B0 / 0x006625D0 / 0x00666B30 / 0x006B0090) or 0x0065DC80 (action object; caller 0x01419AC0):
// both hooked; a request on a held ActionComponent that is not ours (g_ourActionCall) is refused (returns 0, the same as
// the engine's own "alias not resolved" path). Not covered: 0x006695F0 -> 0x00669220 -> 0x006B0090 (script binding).
bool     InstallActionHold();                                 // init only
bool     HoldDead(void* ent, uint32_t handle, uintptr_t* acOut);   // owner thread; false: no Human / action component / table full
void     UnholdAc(uintptr_t ac);                              // by the ActionComponent HoldDead gave (the body may be freed)
struct HoldStats { uint32_t holds, blocked, stale, full; };
HoldStats HoldCounters();
bool     HoldBlocked(uintptr_t ac, uint32_t& count, uint32_t& lastAlias);   // engine requests refused on this body so far

}  // namespace v2::engine::npc

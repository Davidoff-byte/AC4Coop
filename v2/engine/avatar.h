#pragma once
// Engine layer: the local player's avatar state (docs/v2/design/phase2-foot.md). A port of v1 Phase1::CaptureLocalState
// (src/phase1.cpp:1655-1901 at v1-final) without its probes: the fields v1's receiver consumes at carry = 2.
// Game tick only (R1). Engine calls: World::GetCurrentWorld 0054D4D0, ManagedObject::GetObjectID 009F0B50, World::GetPlayer 0070E810, AIEntityHelper::GetHuman
// 013905A0, AIActor::GetCurrentContextID 0052C2E0, Human::GetActionComponent 005FC110, ActionComponent controller 00666BB0,
// GetCurrentAction 00666C80, GetCurrentActionRatio 00667170, GetTimeScale 00667540, GetBlendFactor 00667590
// (decomp/units.json). Raw reads (matrix, evaluator, action) go through mem::Read.
#include <cstdint>

namespace v2::engine::avatar {

constexpr int kMaxBlends = 46;   // v1 BLEND_MAX (netstate.h:5): the ground move cycle's 46-slot blend tree

struct Pose {
    uint64_t worldId;
    float    pos[3];             // Entity m_GlobalMatrix M41..M43
    float    quat[4];            // HookMath::FromMatrix of the rotation rows (round trip exact, test_hookmath)
    int32_t  contextId;          // AIActor::GetCurrentContextID(1); on PC the ground value is 4
};

struct Anim {
    uint32_t alias;              // current action's alias (action + 8)
    uint16_t channel;            // its body-part channel (*(action + 0x0C) + 8), 0xFFFF if none
    int8_t   layer;              // action + 0x10 (0..15 are valid)
    uint8_t  isTransition;       // evaluator + 0x258
    float    ratio;              // playback phase
    float    timeScale;          // never 0 (1.0 when unknown: 0 freezes the puppet's animation)
    float    blendInLen;         // evaluator + 0x1C8 (-1 = none)
    float    blendInStartFromEnd;   // + 0x1CC
    float    blendInTargetStart;    // + 0x1D0
    uint16_t blendInFlags;          // + 0x1DC
    uint8_t  blendCount;            // <= kMaxBlends
    float    blends[kMaxBlends];
};

bool InWhiteRoom(void* world);              // the loadout / test world: never capture or spawn there
bool CaptureLocal(Pose& pose, Anim& anim);  // false: no world, white room, or no player Human
// The local player entity's m_GlobalMatrix (rows: rotation, M41..M43 position); false as CaptureLocal (phase 4b-2 deck pose).
bool PlayerMatrix(float m16[16]);

}  // namespace v2::engine::avatar

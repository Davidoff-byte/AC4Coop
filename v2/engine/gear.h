#pragma once
// Engine layer: the partner's equipment on its puppet (2026-12-06, the owner's bug 7 remainder "equipment doesnt show").
// Read in IDA (AC4BFSP.exe) and live (host pid 7368, play66 build) 2026-12-06:
//   - A worn weapon is its own entity (WeaponComponent, Visual, SoundBank, Sound, RigidBody, Anim/VisualTrail). The player had
//     5 within 1.3 m; the puppet (built from the player's selector) has none: nothing spawns them for it.
//   - Its Hierarchy (entity +0x8): +0x00 the local matrix (4x4, row-major, translation in row 4), +0x40 the owner entity,
//     +0x50 the father kind (1: entity handle at +0x54; 2: a bone, skeleton handle at +0x58 and the bone index in the byte
//     at +0x5C). Readers: sub_6B7D80 (kind 1/2 validity), sub_4D4E40 (father matrix by kind), sub_6BC040 (local from global).
//     Live: all 5 weapons kind 2, father handle -> the player's SkeletonComponent (vtable 0x01E41E58), bones 0xE8, 0xE3, ...
//   - Bone world matrix: sub_4A1C90 calls sub_75A3D0 thiscall(this = *(skeleton + 0x138), int bone, out matrix), retn 8
//     (it aligns its own stack); sub_758E50 composes the pose bone with the skeleton root (world space unless flag 0x8000000).
//     sub_4A1C90 first refreshes the pose (sub_43ACE0) when skeleton byte +0x335 has bit 0x20; so do we (play68 skipped those
//     frames instead: 90 % of the puppet's ticks missed).
//   - Retargeting a weapon's father handle to the puppet's skeleton does NOT move it (live 2026-12-06: the weapon stayed on the
//     player): the father is only pulled while skeleton +0x335 bit 0x20 is set (sub_4D0F40), so something else pushes worn
//     weapons. Hence our own drive: each tick a clone gets global = local x bone(puppet skeleton).
//   - Clone: sub_527BA0 thiscall(Entity* src, Entity** out), the engine's instantiate (Begin(0,1) / vt[3] Duplicate / End;
//     SmokeBomb_Spawn 0x01462DB0 uses it on its template). The clone's father kind is set to 0 so no engine father pull or push
//     targets the player's skeleton. S-gear play69 (2026-12-06): each player kept its own 5 weapons and neither copy crashed in
//     6 min; UNVERIFIED beyond that: whether a clone is fully inert (e.g. in combat, draws, saves).
#include <cstdint>
#include "HookMath.h"

namespace v2::engine::gear {

constexpr int kMax = 8;
struct Set {
    void*               clone[kMax] = {};
    uint8_t             bone[kMax] = {};
    HookMath::Transform local[kMax];
    int                 n = 0;
};

// Tick (local player's update): clone the local player's bone-attached entities onto `puppet`'s world. Logs a self-check per
// source (bone x local vs its real global matrix). Returns the clones made, -1 when not ready (no player / skeleton).
int  Attach(void* puppet, Set& s);
// Tick: every clone onto its bone of `puppet`'s skeleton. Returns how many were written (0 when the pose is not readable).
int  Drive(void* puppet, const Set& s);
// Removes the clones (World::RemoveEntity); engineFreed: the world was reloaded and freed them, only forget the pointers.
void Release(Set& s, bool engineFreed);
// The world-space matrix of `bone` of the SkeletonComponent of `ent`; false when unreadable.
bool BoneOf(void* ent, uint8_t bone, HookMath::Transform& out);

}  // namespace v2::engine::gear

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

// [Coop] PuppetSkinDiag: the puppet skeleton's current pose and its root (gear.cpp SkinProbe), read-only.
struct SkinSnap { uint8_t flags = 0; uint32_t stamp = 0, pose = 0; float root[3] = {}, ent[3] = {}, skelRoot[3] = {}; };
bool SkinProbe(void* ent, SkinSnap& out);

constexpr int kMax = 8;
struct Set {
    void*               clone[kMax] = {};
    uint8_t             bone[kMax] = {};
    HookMath::Transform local[kMax];
    uint8_t             wtype[kMax] = {};     // the clone's WeaponComponent +0x30 (WeaponType): the key across copies
    uint8_t             hidden[kMax] = {};
    uint8_t             unposed[kMax] = {};   // [Coop] PuppetWeaponTemplates: a partner-only weapon not yet given a bone (not driven)    // the hidden bit last applied to the clone (Entity flags +0x50 bit 7)
    int                 n = 0;
    int                 meshSet = 0, meshPending = 0;   // [Coop] PuppetWeapons: clones given the partner's mesh / waiting for it
    int                 tplSet = 0;   // [Coop] PuppetWeaponTemplates: clones made from the partner's own weapon template
};

// [Coop] PuppetGear=2: one worn weapon of the local player as the partner needs it to mirror draw / sheath / hide.
// Live 2026-12-06 (host pid 9664): the 5 worn weapons carry WeaponType 0x1A, 7, 8, 0x1E, 0xE (WeaponComponent vtable
// 0x027106A8, u32 +0x30), the same on both copies, and kind 2 / bones 232, 227, 25, 224, 230 / local translation 0 while
// sheathed. How a draw changes them (bone, kind, local or the hidden bit) is UNVERIFIED: the stream carries all four.
struct Worn {
    uint8_t             type, kind, bone, hidden;   // kind: the source's Hierarchy +0x50 (2 = bone)
    HookMath::Transform local;
    uint64_t            mesh = 0;   // [Coop] PuppetWeapons: its Visual's mesh object id (Visual +0xC handle, 0: none)
    uint64_t            item = 0;   // [Coop] PuppetWeaponItems: its WeaponComponent ItemSettings object id (+0x38 handle, 0: none)
};

// Tick (local player's update): clone the local player's bone-attached entities onto `puppet`'s world. Logs a self-check per
// source (bone x local vs its real global matrix). Returns the clones made, -1 when not ready (no player / skeleton).
// [Coop] PuppetWeapons: with `meshes` (wtype[i] -> wmesh[i], n of them), a clone whose type has a partner mesh other than
// its source's gets that mesh before it enters the world: its Visual (vtable 0x01E7F568) +0xC handle is assigned with the
// engine's handle copy sub_A2D870(dst, src, 0) (cdecl; the Visual clone sub_87D2A0 copies +0xC the same way). The mesh is
// held through engine/puppet HeldResource (Mesh vtable 0x02595BC8, load asked once). UNVERIFIED that a Visual draws a mesh
// assigned before AddEntity (+0x10, the Visual's own instance object, is left as cloned): the live run decides.
// [Coop] PuppetWeaponTemplates: with `templates` (parallel to wtypes, n of them; null entries allowed), a type whose
// partner template entity is given is instantiated from it (sub_527BA0, as SmokeBomb_Spawn 0x01462DB0 does with its
// template) instead of from our own worn weapon; no mesh swap then. UNVERIFIED live that the template's hierarchy and
// components behave like a worn weapon's clone: the [Gear] lines and the run decide.
int  Attach(void* puppet, Set& s, const uint8_t* wtypes = nullptr, const uint64_t* meshes = nullptr, int nMeshes = 0,
            void* const* templates = nullptr);
uint64_t VisualMeshId(uint32_t ent);   // its Visual's mesh object id, 0: none
// Tick: every clone onto its bone of `puppet`'s skeleton. Returns how many were written (0 when the pose is not readable).
int  Drive(void* puppet, const Set& s);
// Tick: the local player's bone-attached weapons (cached; rescanned when one fails validation or every 5 s).
int  ReadWorn(Worn out[kMax]);
// Tick: one of the local player's worn weapon entities with this WeaponType (refreshes the ReadWorn cache), or nullptr.
// HitFx (2026-12-07): the sound set source for a replayed hit whose attacker body holds no weapon here.
void* LocalWeaponOfType(int type);
// Tick: the first bone-attached weapon entity (a WeaponComponent) worn by `body` (any character), its WeaponType in
// *typeOut; nullptr when none. HitFx: the replica attacker's own sword as the hit sound's source (S-combat-own 2026-12-07:
// FightScope type 1 vs the player's worn types 7 / 8 / 14 / 26 / 30, so a same-type match found none).
void* WornWeaponOf(void* body, int* typeOut);
// Tick: mirror the partner's worn state on the clones, matched by WeaponType. kind 2 sets bone + local; other kinds keep
// the last pose. A hidden change goes through Entity::SetIsHidden (0x0050EA80). Returns the entries that matched a clone.
int  Apply(Set& s, const Worn* w, int n);
// Removes the clones (World::RemoveEntity); engineFreed: the world was reloaded and freed them, only forget the pointers.
void Release(Set& s, bool engineFreed);
// The world-space matrix of `bone` of the SkeletonComponent of `ent`; false when unreadable.
bool BoneOf(void* ent, uint8_t bone, HookMath::Transform& out);
// The WeaponType of an entity's WeaponComponent (vt 0x027106A8, +0x30), -1 when none. Pure reads.
int  WeaponTypeOfEntity(void* ent);

}  // namespace v2::engine::gear

#pragma once
// Engine layer: the local player's land notoriety (phase 3D, S-stealth's hostile context; DevTools pilot command only).
// IDA 2026-11-30 (AC4BFSP.exe, imagebase 0x400000):
//  - the manager is the global dword_4DECBE0; its sub-object *(mgr+0x0C) holds, per type, a level and points: type 1 at
//    +188 / +196, any other type at +216 / +224 (sub_1239030 / sub_1239050);
//  - type 1 is the naval one: its validator sub_1271A30 checks the player's ship (mgr+576 handle, entity +936) and the
//    boarding choice sub_130CA30 ("Free" / "Sink" / "Seize") reads it; sub_169DEE0 forces it to level 4;
//  - type 0 is the land one, levels 0..3: sub_191CC80 switches on sub_1239030(mgr, 0) over 0..3;
//  - the setter sub_126FAC0 (__thiscall on the manager, 6 stack args, retn 18h): (level, points, flag, type, a5, a6);
//    the engine's own lowering of a non-naval level (sub_1276F20 mode 1) passes points 0.
// S-stealth runs B-1, 1 and B-2 used type 1 level 4 (the naval level): no land effect expected; corrected 2026-11-30.
// Notoriety is per machine: each copy's own player. Game thread only.

namespace v2::engine::notoriety {

struct Info { int level; int points; int naval; int enabled; };   // land level/points (type 0), naval level; level -1 = no manager
Info Get();
bool SetLandMax();   // land level 3, points 0 (type 0, a5 1, a6 1); false = no manager
bool ClearLand();    // land level 0 (type 0, a5 0, a6 0, as sub_1095AB0 clears the naval one)

}  // namespace v2::engine::notoriety

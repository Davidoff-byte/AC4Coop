#pragma once
// Engine layer: the local player's notoriety (wanted level), land and naval. Map: docs/v2/design/shared-notoriety.md.
// IDA 2026-11-30 / 2026-12-01 (AC4BFSP.exe, imagebase 0x400000):
//  - the manager is the global dword_4DECBE0 (its ctor sub_127B0E0, vtable 0x026A6B60); its sub-object *(mgr+0x0C)
//    (NotorietyLogic) holds one block per type: type 1 (naval) at +188, any other type (land, 0) at +216:
//    +0 level, +4 previous level, +8 points, +12 points rate (float), +16/+20/+24 this / next / previous level's
//    descriptor (sub_138FA10, sub_13CC960); getters sub_1239030 (level) / sub_1239050 (points);
//  - type 1 is the naval one: its validator sub_1271A30 checks the player's ship, the boarding choice sub_130CA30
//    ("Free" / "Sink" / "Seize") reads it, sub_169DEE0 forces it to level 4; type 0 is land, levels 0..3 (sub_191CC80);
//  - the setter sub_126FAC0 (__thiscall on the manager, 6 stack args, retn 18h): (level, points, lock, type, fx, release).
//    lock is written to mgr+377; level goes through sub_13CA0D0 -> sub_13C9FE0 (fx: the level's on-change and enter
//    effect lists; always the change event on the manager's bus mgr+504; release: a naval level 0 unspawns the requests
//    listed at logic +256), points through sub_13CEB80 (mgr+571 set) or sub_138FAA0;
//  - the engine's own lowering (sub_1276F20, the poster / herald / official / harbour commands) and its raise to 2
//    (sub_126FB60) pass fx 1, release 1; its points-only changes (crimes sub_1276C30 / sub_1276D00 / sub_1276E70 /
//    sub_1276A10, the naval sub_127A120) call sub_13CEB80 (thiscall on the sub-object, (points, type), retn 8);
//  - every natural change first asks the validator sub_1271A30 (thiscall on the manager, (type), retn 4): sub-object
//    set, mgr+571 (system on), mgr+377 == 0 (not locked), land: mgr+580 == 0 (no forced-notoriety scope), naval: the
//    player's ship context (+0x3A8 of sub_FB3220(sub_11CE080(mgr+576)) set) and sub_169DC80(3) false.
// Notoriety is per machine: each copy's own player. Game thread only.
#include <cstdint>

namespace v2::engine::notoriety {

enum Type : int { kLand = 0, kNaval = 1 };

struct Info { int level; int points; int naval; int enabled; };   // land level/points (type 0), naval level; level -1 = no manager
Info Get();
bool SetLandMax();   // land level 3, points 0 (type 0, a5 1, a6 1); false = no manager
bool ClearLand();    // land level 0 (type 0, a5 0, a6 0, as sub_1095AB0 clears the naval one)
bool SetNavalMax();  // naval level 4, points 0 (type 1, lock 0, fx 1, release 1: sub_169DEE0's call); false = no manager
bool ClearNaval();   // naval level 0 (type 1, lock 0, fx 0, release 0: sub_1095AB0's call)

// sync/notoriety (shared wanted level). Read: false = no manager or no sub-object. Free: the engine's own validator
// sub_1271A30 for that type (a natural change of that type would be accepted now). Apply: a level change goes through the
// setter with fx 1, release 1 (sub_1276F20's lowering); a points-only change through sub_13CEB80 (the crime paths).
uint32_t Logic();                                   // *(mgr+0x0C), 0 = none (a new one = a reload)
bool     Read(int type, int* level, int* points);
bool     Free(int type);
bool     Apply(int type, int level, int points);    // false = no manager / sub-object

}  // namespace v2::engine::notoriety

#include "notoriety.h"
#include "../core/mem.h"

#include <cstdint>

namespace v2::engine::notoriety {
namespace {

constexpr uintptr_t kMgr = 0x04DECBE0;   // dword_4DECBE0
constexpr int kLandMax = 3, kNavalMax = 4;
constexpr uint32_t kOffLogic = 0x0C, kOffLand = 216, kOffNaval = 188;   // mgr+0x0C; sub_1239030 / sub_1239050 (+0 level, +8 points)
typedef void(__thiscall* Set_t)(void* mgr, int level, int points, int lock, int type, int fx, int release);   // sub_126FAC0, retn 18h
typedef bool(__thiscall* Valid_t)(void* mgr, int type);                                                  // sub_1271A30, retn 4
typedef int(__thiscall* Points_t)(void* logic, int points, int type);                                     // sub_13CEB80, retn 8
const Set_t kSet = (Set_t)0x0126FAC0;

uint32_t Mgr() { uint32_t m = 0; return mem::Read(kMgr, &m) ? m : 0; }

}  // namespace

Info Get() {
    Info i{ -1, 0, -1, 0 };
    const uint32_t m = Mgr();
    if (!m) return i;
    uint32_t sub = 0; uint8_t en = 0;
    mem::Read(m + 572, &en); i.enabled = en;
    if (!mem::Read(m + 0x0C, &sub) || !sub) return i;
    mem::Read(sub + 216, &i.level); mem::Read(sub + 224, &i.points); mem::Read(sub + 188, &i.naval);
    return i;
}

bool SetLandMax() {
    const uint32_t m = Mgr();
    if (!m) return false;
    kSet((void*)(uintptr_t)m, kLandMax, 0, 0, kLand, 1, 1);
    return true;
}

bool ClearLand() {
    const uint32_t m = Mgr();
    if (!m) return false;
    kSet((void*)(uintptr_t)m, 0, 0, 0, kLand, 0, 0);
    return true;
}

bool SetNavalMax() {
    const uint32_t m = Mgr();
    if (!m) return false;
    kSet((void*)(uintptr_t)m, kNavalMax, 0, 0, kNaval, 1, 1);   // sub_169DEE0 0x0169DF42: (4, saved points, lock 0, naval, fx 1, release 1)
    return true;
}

bool ClearNaval() {
    const uint32_t m = Mgr();
    if (!m) return false;
    kSet((void*)(uintptr_t)m, 0, 0, 0, kNaval, 0, 0);           // sub_1095AB0 0x01095B18: (0, 0, 0, 1, 0, 0)
    return true;
}

uint32_t Logic() {
    const uint32_t m = Mgr();
    uint32_t sub = 0;
    return m && mem::Read(m + kOffLogic, &sub) ? sub : 0;
}

bool Read(int type, int* level, int* points) {
    const uint32_t sub = Logic();
    if (!sub) return false;
    const uint32_t blk = sub + (type == kNaval ? kOffNaval : kOffLand);
    return mem::Read(blk, level) && mem::Read(blk + 8, points);
}

bool Free(int type) {
    const uint32_t m = Mgr();
    if (!m || !Logic()) return false;
    return ((Valid_t)0x01271A30)((void*)(uintptr_t)m, type);
}

bool Apply(int type, int level, int points) {
    const uint32_t m = Mgr(), sub = Logic();
    if (!m || !sub) return false;
    int cur = -1, curPts = 0;
    if (!Read(type, &cur, &curPts)) return false;
    if (cur != level) {
        // sub_1276F20 (0x01277057) lowers a level with (level, points, 0, type, 1, 1); sub_126FB60 raises land to 2 the same way
        kSet((void*)(uintptr_t)m, level, points, 0, type, 1, 1);
    } else if (curPts != points) {
        // the crime paths (sub_1276C30 0x01276CF0, sub_127A120 0x0127A1E1) add points through sub_13CEB80 on the sub-object
        ((Points_t)0x013CEB80)((void*)(uintptr_t)sub, points, type);
    }
    return true;
}

}  // namespace v2::engine::notoriety

#include "notoriety.h"
#include "../core/mem.h"

#include <cstdint>

namespace v2::engine::notoriety {
namespace {

constexpr uintptr_t kMgr = 0x04DECBE0;   // dword_4DECBE0
constexpr int kLand = 0, kLandMax = 3;
typedef void(__thiscall* Set_t)(void* mgr, int level, int points, int flag, int type, int a5, int a6);   // sub_126FAC0, retn 18h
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

}  // namespace v2::engine::notoriety

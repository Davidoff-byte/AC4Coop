// engine/weather (weather.h).
#include "weather.h"
#include "ship.h"
#include "world.h"
#include "../core/mem.h"

namespace v2::engine::weather {
namespace {

uintptr_t Deref(uintptr_t handleField) {   // a handle container's object: c[0] & (c[2] >> 31), the engine's own test
    uint32_t c = 0, o = 0; int32_t f = 0;
    if (!mem::Read(handleField, &c) || !c || c == 0x04DD5F8Cu || !mem::Read(c, &o) || !mem::Read(c + 8, &f)) return 0;
    return f < 0 ? o : 0;
}

uintptr_t Wam() {
    void* w = CurrentWorld();
    uint32_t m = 0;
    // identity: its constructor sub_44E420 stores the shared block at +0xB4 (0x44E53F), whatever the derived class
    return w && mem::Read((uintptr_t)w + 0x91C, &m) && m && mem::ReadOr<uint32_t>(m + 0xB4, 0) == 0x027485B8u ? m : 0;
}

uintptr_t Season(uintptr_t wam) { return wam ? Deref(wam + 0x28) : 0; }

}  // namespace

bool Read(State* s) {
    const uintptr_t wam = Wam(), sea = Season(wam);
    if (!sea) return false;
    uint32_t cur = 0, goal = 0;
    if (!mem::Read(sea + 0x42, &s->presets) || !mem::Read(sea + 0x4C, &cur) || !mem::Read(sea + 0x50, &goal)) return false;
    s->cur = (int8_t)cur; s->goal = (int8_t)goal;
    s->busy = mem::ReadOr<uint8_t>(wam + 0xFC, 0);
    s->stopRandom = mem::ReadOr<uint8_t>(wam + 0xB1, 0);
    return s->presets > 0 && s->presets < 64;
}

void StopRandom(bool on) {
    const uintptr_t wam = Wam();
    if (wam && mem::Readable((void*)(wam + 0xB1), 1)) *(volatile uint8_t*)(wam + 0xB1) = on ? 1 : 0;
}

bool Request(int index, bool smooth) {
    const uintptr_t wam = Wam(), sea = Season(wam);
    uint32_t g = 0, list = 0; uint16_t n = 0;
    if (!sea || !mem::Read(wam + 0xB4, &g) || g != 0x027485B8u || !mem::Read(sea + 0x3C, &list) || !list ||
        !mem::Read(sea + 0x42, &n) || index < 0 || index >= n)
        return false;
    const uintptr_t entry = list + 4u * (uint32_t)index;          // &presets[index]: a handle container pointer
    if (!mem::ReadOr<uint32_t>(entry, 0)) return false;
    *(volatile uint8_t*)(uintptr_t)(g + 0x3D) = smooth ? 1 : 0;   // as sub_40EBD0 sets byte_27485F5 first
    using Fn = char(__thiscall*)(void*, void*, char, char);
    ((Fn)0x00434A90u)((void*)(uintptr_t)g, (void*)entry, 1, 0);   // a3 = 1: random off, a4 = 0: no jump
    return true;
}

namespace {
uintptr_t Tod() {
    void* w = CurrentWorld();
    uint32_t m = 0;
    return w && mem::Read((uintptr_t)w + 0x8F0, &m) && m && mem::Readable((void*)(uintptr_t)m, 0xB8) &&
           mem::ReadOr<uint32_t>(m, 0) == 0x01E3F878u ? m : 0;
}
}  // namespace

bool TimeOfDay(float* hours) {
    const uintptr_t m = Tod();
    uint32_t clk = 0; float h = -1.0f;
    if (!m || !mem::Read(m + 0xB4, &clk) || !clk || !mem::Read(clk, &h) || !(h >= 0.0f && h < 24.0f)) return false;
    *hours = h;
    return true;
}

bool SetTimeOfDay(float hours) {
    const uintptr_t m = Tod();
    if (!m || !(hours >= 0.0f && hours < 24.0f) || mem::ReadOr<uint32_t>(0x01E3F878u + 0x6C, 0) != 0x0040D0C0u) return false;
    using Fn = int(__thiscall*)(void*, float);
    ((Fn)0x0040D0C0u)((void*)m, hours);
    return true;
}

float Beaufort(void* shipEnt) {
    uint32_t c[96];
    const int n = ship::ComponentPtrs(shipEnt, c, 96);
    for (int k = 0; k < n; ++k) {
        if (!c[k] || mem::ReadOr<uint32_t>(c[k], 0) != 0x0272D378u) continue;   // ShipPhysicComponent
        const uint32_t ocean = mem::ReadOr<uint32_t>(c[k] + 0x360, 0);
        float b = -1.0f;
        return ocean && mem::Read(ocean + 0x48C, &b) && b > -1.0f && b < 20.0f ? b : -1.0f;
    }
    return -1.0f;
}

}  // namespace v2::engine::weather

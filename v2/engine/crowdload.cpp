#include "crowdload.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include <atomic>
#include <cstring>

namespace v2::engine::crowdload {
namespace {
using Getter = double(__thiscall*)(void*);
Getter g_inner = nullptr, g_outer = nullptr, g_outerZone = nullptr;
float g_outerM = 0.0f, g_keepM = 0.0f;
std::atomic<uint32_t> g_calls{0};
std::atomic<uint32_t> g_oo{0}, g_on{0}, g_io{0}, g_in{0};   // float bits

uint32_t Bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
float Flt(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

double __fastcall InnerDetour(void* self, void*) {
    const float o = (float)g_inner(self);
    float r = o;
    if (g_keepM > r) r = g_keepM;
    if (g_outerM > 0.0f && r > g_outerM) r = g_outerM > o ? g_outerM : o;   // never past the outer radius
    g_io.store(Bits(o), std::memory_order_relaxed); g_in.store(Bits(r), std::memory_order_relaxed);
    g_calls.fetch_add(1, std::memory_order_relaxed);
    return r;
}
double __fastcall OuterDetour(void* self, void*) {
    const float o = (float)g_outer(self);
    const float r = g_outerM > o ? g_outerM : o;
    g_oo.store(Bits(o), std::memory_order_relaxed); g_on.store(Bits(r), std::memory_order_relaxed);
    g_calls.fetch_add(1, std::memory_order_relaxed);
    return r;
}
double __fastcall OuterZoneDetour(void* self, void*) {
    const float o = (float)g_outerZone(self);
    const float base = g_outer ? (float)g_outer(self) : o;   // the uncapped value (0x01C0DD50, same settings read)
    if (o < base - 0.01f) return o;                           // a zone override is in force: the game's own limit stays
    return g_outerM > o ? g_outerM : o;
}
}  // namespace

bool Install(float outerM, float keepM) {
    g_outerM = outerM > 0.0f ? outerM : 0.0f;
    g_keepM = keepM > 0.0f ? keepM : 0.0f;
    // IDA SP 2026-12-13: both start with `cmp dword ptr [ecx+11Ch], 0` (7 bytes, no relative operand); 0x01C0DD90 with
    // `push ebp; mov ebp, esp; push ecx` first (11 bytes in all).
    static const uint8_t kCmp[] = { 0x83, 0xB9, 0x1C, 0x01, 0x00, 0x00, 0x00 };
    static const uint8_t kZone[] = { 0x55, 0x8B, 0xEC, 0x51, 0x83, 0xB9, 0x1C, 0x01, 0x00, 0x00, 0x00 };
    bool ok = true;
    if (g_outerM > 0.0f) {
        ok &= hooks::FunctionHook("crowdload", "CrowdOuterRadius", 0x01C0DD50, kCmp, sizeof(kCmp), (void*)&OuterDetour, (void**)&g_outer);
        ok &= hooks::FunctionHook("crowdload", "CrowdOuterRadiusZone", 0x01C0DD90, kZone, sizeof(kZone), (void*)&OuterZoneDetour, (void**)&g_outerZone);
    }
    if (g_keepM > 0.0f)
        ok &= hooks::FunctionHook("crowdload", "CrowdKeepRadius", 0x01C0DD10, kCmp, sizeof(kCmp), (void*)&InnerDetour, (void**)&g_inner);
    LOGI("[Civ] crowd load radius: outer %.0f m keep %.0f m (0 = vanilla 60 / 15 or the area's own data) -> %s\n", g_outerM, g_keepM, ok ? "hooked" : "REFUSED (bytes differ)");
    return ok;
}

Seen Last() {
    return Seen{ Flt(g_oo.load()), Flt(g_on.load()), Flt(g_io.load()), Flt(g_in.load()), g_calls.load() };
}

}  // namespace v2::engine::crowdload

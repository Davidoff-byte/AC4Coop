#include "fight.h"
#include "../core/clock.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <atomic>

namespace v2::engine::fight {
namespace {

constexpr uint32_t kVtFde = 0x02700720;   // FightDamageEvent (v1 player_damage_probe.cpp:41)

std::atomic<uintptr_t> g_watch{0};
std::atomic<uint32_t>  g_fde{0}, g_hits{0}, g_nAtt{0};
std::atomic<uint64_t>  g_firstUs{0};
std::atomic<uintptr_t> g_att[16];

typedef int(__fastcall* Vt9_t)(void* ev, void* edx, void* recv);
Vt9_t g_orig = nullptr;

// Engine threads (R3): pure reads, atomics, no engine call, no log.
int __fastcall MyVt9(void* ev, void* edx, void* recv) {
    const int r = g_orig(ev, edx, recv);
    const uintptr_t w = g_watch.load(std::memory_order_relaxed);
    if (!w || (uintptr_t)recv != w || mem::Vtable(ev) != kVtFde) return r;
    g_fde.fetch_add(1, std::memory_order_relaxed);
    uint64_t zero = 0;
    g_firstUs.compare_exchange_strong(zero, clock::NowUs(), std::memory_order_relaxed);
    uint32_t phase = 0, h = 0, hw2 = 0, att = 0;
    if (!mem::Read((uintptr_t)ev + 0x54, &phase) || phase != 1) return r;
    g_hits.fetch_add(1, std::memory_order_relaxed);
    if (mem::Read((uintptr_t)ev + 0x58, &h) && h && mem::Read(h + 8, &hw2) && (int32_t)hw2 < 0 && mem::Read(h, &att) && att) {
        const uint32_t n = g_nAtt.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < n && i < 16; ++i) if (g_att[i].load(std::memory_order_relaxed) == att) return r;
        if (n < 16) { g_att[n].store(att, std::memory_order_relaxed); g_nAtt.store(n + 1, std::memory_order_relaxed); }
    }
    return r;
}

}  // namespace

bool InstallHitWatch() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kPrologue[6] = { 0x55, 0x8B, 0xEC, 0x8B, 0x4D, 0x08 };   // push ebp; mov ebp,esp; mov ecx,[ebp+8]
    s_done = hooks::FunctionHook("fight", "EventListenerFor", 0x0064A080, kPrologue, sizeof(kPrologue), (void*)&MyVt9,
                                 (void**)&g_orig) ? 1 : 0;
    return s_done == 1;
}

void Watch(void* body) { g_watch.store((uintptr_t)body, std::memory_order_relaxed); }

HitCounts Counts() {
    return HitCounts{ g_fde.load(), g_hits.load(), g_nAtt.load(), g_firstUs.load() };
}

void ArmFirst() { g_firstUs.store(0, std::memory_order_relaxed); }

}  // namespace v2::engine::fight

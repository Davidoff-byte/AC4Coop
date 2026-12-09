#include "smoke.h"
#include "../core/clock.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <atomic>

namespace v2::engine::smoke {
namespace {

typedef void*(__cdecl* Spawn_t)(void* thrower, const float* pos);
Spawn_t g_orig = nullptr;

constexpr uint32_t kRing = 32;
struct Slot { std::atomic<uint32_t> seq{0}; Throw t; };
Slot g_ring[kRing];
std::atomic<uint32_t> g_head{0};
uint32_t g_tail = 0;                      // tick only
std::atomic<uint32_t> g_spawned{0};
std::atomic<uint32_t> g_ours{0};          // > 0 while Spawn runs (tick only), so our own spawn is not listed

// Any thread (the thrower's Human update runs on a worker): a ring write, no engine call, no I/O (R3).
void* __cdecl MySpawn(void* thrower, const float* pos) {
    void* r = g_orig(thrower, pos);
    if (r && g_ours.load(std::memory_order_relaxed) == 0) {
        g_spawned.fetch_add(1, std::memory_order_relaxed);
        const uint32_t i = g_head.fetch_add(1, std::memory_order_relaxed);
        Slot& s = g_ring[i % kRing];
        s.t.thrower = thrower; s.t.smoke = r; s.t.us = clock::NowUs();
        s.t.pos[0] = mem::ReadOr<float>((uintptr_t)pos, 0.0f);
        s.t.pos[1] = mem::ReadOr<float>((uintptr_t)pos + 4, 0.0f);
        s.t.pos[2] = mem::ReadOr<float>((uintptr_t)pos + 8, 0.0f);
        s.seq.store(i + 1, std::memory_order_release);
    }
    return r;
}

}  // namespace

bool InstallWatch() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kPro[6] = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08 };   // push ebx; mov ebx,esp; sub esp,8
    s_done = hooks::FunctionHook("smoke", "SmokeBomb_Spawn 1462DB0 (observe)", 0x01462DB0, kPro, sizeof(kPro), (void*)&MySpawn,
                                 (void**)&g_orig) ? 1 : 0;
    return s_done == 1;
}

int Drain(Throw* out, int cap) {
    int n = 0;
    const uint32_t head = g_head.load(std::memory_order_acquire);
    if (head - g_tail > kRing) g_tail = head - kRing;   // overrun: the oldest are lost
    while (g_tail != head && n < cap) {
        Slot& s = g_ring[g_tail % kRing];
        if (s.seq.load(std::memory_order_acquire) != g_tail + 1) break;   // still being written
        out[n++] = s.t;
        ++g_tail;
    }
    return n;
}

void* Spawn(void* worldOf, const float pos[3]) {
    if (!worldOf || !g_orig || !mem::ReadOr<uint32_t>((uintptr_t)worldOf + 0x5C, 0)) return nullptr;
    alignas(16) float v[4] = { pos[0], pos[1], pos[2], 0.0f };
    g_ours.fetch_add(1, std::memory_order_relaxed);
    void* r = ((void*(__cdecl*)(void*, const float*))0x01462DB0)(worldOf, v);   // through the hook: g_ours keeps it unlisted
    g_ours.fetch_sub(1, std::memory_order_relaxed);
    return r;
}

uint32_t Spawned() { return g_spawned.load(std::memory_order_relaxed); }

namespace {
typedef char(__fastcall* Daze_t)(void* self, void* edx, int a2, int a3);
Daze_t g_origDaze = nullptr;
struct DSlot { std::atomic<uint32_t> seq{0}; Daze d; };
DSlot g_dring[kRing];
std::atomic<uint32_t> g_dhead{0};
uint32_t g_dtail = 0;   // tick only

char __fastcall MyDaze(void* self, void* edx, int a2, int a3) {
    const char r = g_origDaze(self, edx, a2, a3);
    (void)self;
    uintptr_t smoke = 0;    // the entity of the handle at [a3 + 8] (0x0163E6B2..C0), as the engine resolves it: the smoke
    const uintptr_t hc = a3 ? mem::ReadOr<uintptr_t>((uintptr_t)a3 + 8, 0) : 0;
    int32_t w2 = 0;
    if (hc && mem::Read(hc + 8, &w2) && w2 < 0) smoke = mem::ReadOr<uintptr_t>(hc, 0);
    const uint32_t i = g_dhead.fetch_add(1, std::memory_order_relaxed);
    DSlot& s = g_dring[i % kRing];
    s.d.victim = (void*)(uintptr_t)a2; s.d.source = (void*)smoke; s.d.us = clock::NowUs();   // a2: the dazed body (smoke.h)
    s.seq.store(i + 1, std::memory_order_release);
    return r;
}
}  // namespace

bool InstallDazeWatch() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kPro[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08 };   // push ebp; mov ebp,esp; sub esp,8
    s_done = hooks::FunctionHook("smoke", "smoke daze reaction 163E5E0 (observe)", 0x0163E5E0, kPro, sizeof(kPro), (void*)&MyDaze,
                                 (void**)&g_origDaze) ? 1 : 0;
    return s_done == 1;
}

int DrainDazes(Daze* out, int cap) {
    int n = 0;
    const uint32_t head = g_dhead.load(std::memory_order_acquire);
    if (head - g_dtail > kRing) g_dtail = head - kRing;
    while (g_dtail != head && n < cap) {
        DSlot& s = g_dring[g_dtail % kRing];
        if (s.seq.load(std::memory_order_acquire) != g_dtail + 1) break;
        out[n++] = s.d;
        ++g_dtail;
    }
    return n;
}

}  // namespace v2::engine::smoke

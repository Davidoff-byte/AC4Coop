// engine/darts (darts.h): two observe-only function hooks; a lock-free ring drained on the tick.
#include "darts.h"
#include "../core/clock.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <atomic>

namespace v2::engine::darts {
namespace {

constexpr uint32_t kRing = 64;
typedef char(__fastcall* Apply_t)(void* self, void* edx, int body, int ctx);
Apply_t g_origBerserk = nullptr, g_origSleep = nullptr;
struct Slot { std::atomic<uint32_t> seq{0}; Hit h; };
Slot g_ring[kRing];
std::atomic<uint32_t> g_head{0};
uint32_t g_tail = 0;   // tick only

void Record(uint8_t kind, char applied, void* self, int body, int ctx) {
    uintptr_t src = 0;   // the object of the handle at [ctx + 8], as the smoke daze resolves it (engine/smoke)
    const uintptr_t hc = ctx ? mem::ReadOr<uintptr_t>((uintptr_t)ctx + 8, 0) : 0;
    int32_t w2 = 0;
    if (hc && mem::Read(hc + 8, &w2) && w2 < 0) src = mem::ReadOr<uintptr_t>(hc, 0);
    const uint32_t i = g_head.fetch_add(1, std::memory_order_relaxed);
    Slot& s = g_ring[i % kRing];
    s.h.kind = kind; s.h.applied = applied ? 1 : 0; s.h.body = (void*)(uintptr_t)body; s.h.source = (void*)src; s.h.params = self;
    s.h.us = clock::NowUs();
    s.seq.store(i + 1, std::memory_order_release);
}

char __fastcall MyBerserk(void* self, void* edx, int body, int ctx) {
    const char r = g_origBerserk(self, edx, body, ctx);
    Record(kBerserk, r, self, body, ctx);
    return r;
}
char __fastcall MySleep(void* self, void* edx, int body, int ctx) {
    const char r = g_origSleep(self, edx, body, ctx);
    Record(kSleep, r, self, body, ctx);
    return r;
}

}  // namespace

bool InstallWatch() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kPro[7] = { 0x55, 0x8B, 0xEC, 0x83, 0x7D, 0x08, 0x00 };   // push ebp; mov ebp,esp; cmp dword [ebp+8],0
    const bool b = hooks::FunctionHook("darts", "berserk reaction apply 1986CC0 (observe)", 0x01986CC0, kPro, sizeof(kPro), (void*)&MyBerserk,
                                       (void**)&g_origBerserk);
    const bool s = hooks::FunctionHook("darts", "sleep reaction apply 1763900 (observe)", 0x01763900, kPro, sizeof(kPro), (void*)&MySleep,
                                       (void**)&g_origSleep);
    s_done = (b || s) ? 1 : 0;
    return s_done == 1;
}

int Drain(Hit* out, int cap) {
    int n = 0;
    const uint32_t head = g_head.load(std::memory_order_acquire);
    if (head - g_tail > kRing) g_tail = head - kRing;
    while (g_tail != head && n < cap) {
        Slot& s = g_ring[g_tail % kRing];
        if (s.seq.load(std::memory_order_acquire) != g_tail + 1) break;
        out[n++] = s.h;
        ++g_tail;
    }
    return n;
}

}  // namespace v2::engine::darts

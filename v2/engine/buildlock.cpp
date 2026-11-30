// See buildlock.h. The detours run on engine threads: atomics only, no logging, no engine calls of their own.
#include "buildlock.h"
#include "../core/hooks.h"

#include <windows.h>
#include <atomic>

namespace v2::engine::buildlock {
namespace {

constexpr uint32_t kOurs = 0x80000000u;   // our build holds the word
constexpr uint32_t kWant = 0x40000000u;   // our build is waiting: new outermost engine applies wait too (no starvation)
constexpr uint32_t kCount = 0x3FFFFFFFu;  // outermost engine applies running now

std::atomic<uint32_t> g_word{0};
std::atomic<uint32_t> g_ourBegins{0}, g_ourBusy{0}, g_engineWaits{0}, g_engineWaitMaxUs{0}, g_overlap{0};
thread_local int  t_depth = 0;            // nesting of the two applies on this thread
thread_local bool t_owner = false;        // this thread holds kOurs (its own nested applies pass)
bool     g_installed = false;
uint64_t g_ticksPerUs = 1;
// The binding context pointer (0x02AC3798: 0 or 0x04DF1EF8). Our build runs with it cleared, as sub_5FD790 clears it
// around a nested apply (0x005FD81B, restored at 0x005FD844): the handlers then skip (sub_7A5DC0 0x007A5F29 tests it).
constexpr uintptr_t kCtxPtr = 0x02AC3798u;
uint32_t g_savedCtx = 0;
std::atomic<uint32_t> g_ctxCleared{0}, g_ctxWasSet{0};

// __thiscall (ecx = the builder, three stack args, retn 0Ch) taken as __fastcall with edx unused.
typedef unsigned(__fastcall* Apply_t)(void* self, void* edx, int* obj, int desc, unsigned mode);
Apply_t g_orig560 = nullptr, g_orig790 = nullptr;

uint64_t Now() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (uint64_t)q.QuadPart; }

void EnterEngine() {
    uint64_t t0 = 0;
    for (int spin = 0;; ++spin) {
        uint32_t s = g_word.load(std::memory_order_acquire);
        if (!(s & (kOurs | kWant))) {
            if (g_word.compare_exchange_weak(s, s + 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                if (s & kCount) g_overlap.fetch_add(1, std::memory_order_relaxed);
                break;
            }
            continue;
        }
        if (!t0) { t0 = Now(); g_engineWaits.fetch_add(1, std::memory_order_relaxed); }
        if (spin < 64) YieldProcessor(); else SwitchToThread();
    }
    if (t0) {
        const uint32_t us = (uint32_t)((Now() - t0) / g_ticksPerUs);
        uint32_t m = g_engineWaitMaxUs.load(std::memory_order_relaxed);
        while (us > m && !g_engineWaitMaxUs.compare_exchange_weak(m, us, std::memory_order_relaxed)) {}
    }
}

unsigned Guarded(Apply_t orig, void* self, void* edx, int* obj, int desc, unsigned mode) {
    const bool outer = t_depth++ == 0 && !t_owner;
    if (outer) EnterEngine();
    const unsigned r = orig(self, edx, obj, desc, mode);
    if (outer) g_word.fetch_sub(1, std::memory_order_acq_rel);
    --t_depth;
    return r;
}

unsigned __fastcall My560(void* self, void* edx, int* obj, int desc, unsigned mode) { return Guarded(g_orig560, self, edx, obj, desc, mode); }
unsigned __fastcall My790(void* self, void* edx, int* obj, int desc, unsigned mode) { return Guarded(g_orig790, self, edx, obj, desc, mode); }

}  // namespace

bool Install() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    g_ticksPerUs = f.QuadPart >= 1000000 ? (uint64_t)f.QuadPart / 1000000 : 1;
    // push ebp; mov ebp,esp; push ebx; mov ebx,[ebp+10h] (both functions, IDA 0x005FD560 / 0x005FD790)
    static const uint8_t kPro[7] = { 0x55, 0x8B, 0xEC, 0x53, 0x8B, 0x5D, 0x10 };
    const bool a = hooks::FunctionHook("buildlock", "EntityBuilder apply 5FD560", 0x005FD560, kPro, sizeof(kPro), (void*)&My560, (void**)&g_orig560);
    const bool b = a && hooks::FunctionHook("buildlock", "EntityBuilder apply 5FD790", 0x005FD790, kPro, sizeof(kPro), (void*)&My790, (void**)&g_orig790);
    // sub_5FD560 is the only filler of the context (via 0x02AC37A0); without b, sub_5FD790's clear/restore of the pointer
    // at 0x02AC3798 stays unguarded (it only toggles it between 0 and 0x04DF1EF8).
    g_installed = a;
    (void)b;
    s_done = a ? 1 : 0;
    return a;
}

bool Installed() { return g_installed; }

bool TryBegin(uint32_t waitUs) {
    if (!g_installed) return true;
    const uint64_t t0 = Now(), lim = (uint64_t)waitUs * g_ticksPerUs;
    g_word.fetch_or(kWant, std::memory_order_acq_rel);
    for (int spin = 0;; ++spin) {
        uint32_t s = g_word.load(std::memory_order_acquire);
        if (!(s & (kCount | kOurs)) &&
            g_word.compare_exchange_weak(s, kOurs, std::memory_order_acq_rel, std::memory_order_relaxed)) {   // clears kWant
            t_owner = true;
            g_ourBegins.fetch_add(1, std::memory_order_relaxed);
            g_savedCtx = *(volatile uint32_t*)kCtxPtr;   // no engine apply runs now (the word is ours)
            if (g_savedCtx) g_ctxWasSet.fetch_add(1, std::memory_order_relaxed);
            *(volatile uint32_t*)kCtxPtr = 0;
            g_ctxCleared.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        if (Now() - t0 > lim) {
            g_word.fetch_and(~kWant, std::memory_order_acq_rel);
            g_ourBusy.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        if (spin < 64) YieldProcessor(); else SwitchToThread();
    }
}

void End() {
    if (!t_owner) return;
    *(volatile uint32_t*)kCtxPtr = g_savedCtx;      // as sub_5FD790 restores it
    t_owner = false;
    g_word.fetch_and(~kOurs, std::memory_order_acq_rel);
}

Stats GetStats() {
    return Stats{ g_ourBegins.load(), g_ourBusy.load(), g_engineWaits.load(), g_engineWaitMaxUs.load(), g_overlap.load(),
                  g_ctxCleared.load(), g_ctxWasSet.load() };
}

}  // namespace v2::engine::buildlock

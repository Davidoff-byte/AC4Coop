// engine/coordgate (coordgate.h): the AI-coordinator gate.
#include "coordgate.h"

#include <atomic>
#include <windows.h>
#include "../core/hooks.h"

namespace v2::engine::coordgate {
namespace {

std::atomic<int> g_own{0}, g_coord{0};   // owner sections inside / coordinator updates running
bool g_on = false;                       // set once at init (Install), read-only afterwards
thread_local int t_own = 0;              // this thread is inside an owner section

std::atomic<uint64_t> s_entered{0}, s_deferred{0}, s_forced{0}, s_runs{0}, s_waits{0}, s_timeouts{0}, s_nested{0};
std::atomic<uint32_t> s_waitMax{0};

typedef void(__fastcall* Update_t)(void* self, void* edx);   // __thiscall, no stack arguments
Update_t g_origMt = nullptr, g_origSt = nullptr;

double g_qpcPerUs = 0.0;
inline uint64_t NowTicks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return (uint64_t)t.QuadPart; }

void CoordEnter() {
    g_coord.fetch_add(1, std::memory_order_seq_cst);
    s_runs.fetch_add(1, std::memory_order_relaxed);
    if (t_own) { s_nested.fetch_add(1, std::memory_order_relaxed); return; }   // our own section ran this job inline
    if (g_own.load(std::memory_order_seq_cst) == 0) return;
    s_waits.fetch_add(1, std::memory_order_relaxed);
    const uint64_t t0 = NowTicks();
    uint64_t us = 0;
    while (g_own.load(std::memory_order_seq_cst) != 0) {
        us = (uint64_t)((double)(NowTicks() - t0) / g_qpcPerUs);
        if (us > 2000) { s_timeouts.fetch_add(1, std::memory_order_relaxed); break; }
        YieldProcessor();
    }
    uint32_t m = s_waitMax.load(std::memory_order_relaxed);
    while (us > m && !s_waitMax.compare_exchange_weak(m, (uint32_t)us, std::memory_order_relaxed)) {}
}
void CoordLeave() { g_coord.fetch_sub(1, std::memory_order_seq_cst); }

void __fastcall MyUpdateMt(void* self, void* edx) { CoordEnter(); g_origMt(self, edx); CoordLeave(); }
void __fastcall MyUpdateSt(void* self, void* edx) { CoordEnter(); g_origSt(self, edx); CoordLeave(); }

}  // namespace

bool Install() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_qpcPerUs = (double)f.QuadPart / 1e6;
    // 0x0059BD50 UpdateCoordinatorMultiThreaded: push ebp; mov ebp,esp; sub esp,0Ch
    static const uint8_t kMt[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C };
    // 0x0059BCA0 UpdateCoordinatorSingleThreaded: push ebp; mov ebp,esp; sub esp,8
    static const uint8_t kSt[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08 };
    const bool mt = hooks::FunctionHook("coordgate", "UpdateCoordinatorMultiThreaded", 0x0059BD50, kMt, sizeof(kMt),
                                        (void*)&MyUpdateMt, (void**)&g_origMt);
    const bool st = mt && hooks::FunctionHook("coordgate", "UpdateCoordinatorSingleThreaded", 0x0059BCA0, kSt, sizeof(kSt),
                                              (void*)&MyUpdateSt, (void**)&g_origSt);
    g_on = mt && st;   // with only the MT hook in, the ST update would run ungated: count it as refused
    s_done = g_on ? 1 : 0;
    return g_on;
}

bool Active() { return g_on; }

Section::Section(uint32_t waitUs) : m_in(true), m_counted(false) {
    if (!g_on) return;
    const uint64_t t0 = waitUs ? NowTicks() : 0;
    for (;;) {
        g_own.fetch_add(1, std::memory_order_seq_cst);
        if (g_coord.load(std::memory_order_seq_cst) == 0 || t_own) break;   // nested: this thread is already inside
        g_own.fetch_sub(1, std::memory_order_seq_cst);
        if (!waitUs) {
            s_deferred.fetch_add(1, std::memory_order_relaxed);
            m_in = false;
            return;
        }
        if ((double)(NowTicks() - t0) / g_qpcPerUs > (double)waitUs) {   // enter anyway: the old behaviour, counted
            g_own.fetch_add(1, std::memory_order_seq_cst);
            s_forced.fetch_add(1, std::memory_order_relaxed);
            break;
        }
        YieldProcessor();
    }
    m_counted = true;
    ++t_own;
    s_entered.fetch_add(1, std::memory_order_relaxed);
}

Section::~Section() {
    if (!m_counted) return;
    --t_own;
    g_own.fetch_sub(1, std::memory_order_seq_cst);
}

Stats Read() {
    return Stats{ s_entered.load(), s_deferred.load(), s_forced.load(), s_runs.load(), s_waits.load(), s_timeouts.load(), s_nested.load(),
                  s_waitMax.load() };
}

}  // namespace v2::engine::coordgate

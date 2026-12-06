#pragma once
// Local monotonic clock (QPC, microseconds). The shared host timeline is net/peerclock (R10).
#include <windows.h>
#include <atomic>
#include <cstdint>

namespace v2::clock {

// [Net] ClockSkewSec (DevTools builds only; 2026-12-06, two-machine run 1): added to this copy's clock, so two copies on
// one PC read clocks as far apart as two PCs' uptimes (run 1: the guest's 232833 s ahead of the host's). Set once in
// DllMain right after the ini is read, before any other reader.
inline std::atomic<int64_t> g_skewUs{0};

inline uint64_t NowUs() {
    static const uint64_t freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (uint64_t)f.QuadPart; }();
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    const uint64_t q = (uint64_t)c.QuadPart;
    return (q / freq) * 1000000ull + (q % freq) * 1000000ull / freq + (uint64_t)g_skewUs.load(std::memory_order_relaxed);
}

}  // namespace v2::clock

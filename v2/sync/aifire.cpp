// sync/aifire ([Log] AiFire, default 0; read-only probe for docs/v2/re/ship-visuals.md R2 "which fire route do AI ships
// use", UNPROVEN statically). Detours on the three group-volley implementations (checked in IDA 2026-12-10): all thiscall,
// 6 stack args, the 6th a byte* "fired" out cleared on entry (0x01724940: `mov eax,[ebp+1Ch]` .. `*a7 = 0`):
//   0 sub_1724940  fire by side      (data ref 0x029D9AF8; prologue 55 8B EC 8B 45 1C)
//   1 0x01747BF0   fire by side (2)  (no function in the idb, no xref; the same prologue)
//   2 sub_1724AE0  targeted          (data ref 0x029D9B10; aligned frame 53 8B DC 83 EC 08)
// this+0xC = the cannon owner; owner+0x5C = its ship entity (sub_1724940 reads v7 = this[3] and v7+92). Counts calls and
// fired calls per (implementation, ship entity); every 5 s one line per ship seen, with its sync/ships NetId (host).
#include "aifire.h"
#include "ships.h"
#include "../core/config.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../sdk/naval.h"
#include "../net/net.h"

#include <atomic>

namespace v2::aifire {
namespace {

using FireFn = int(__thiscall*)(void*, int, int, int, int, int, uint8_t*);
FireFn g_orig[3] = {};
constexpr int kRows = 64;
struct Row { std::atomic<uintptr_t> ent{0}; std::atomic<uint32_t> calls[3] = {}, fired[3] = {}; };
Row g_rows[kRows];
std::atomic<uint32_t> s_full{0};

void Count(int impl, void* self, const uint8_t* out) {
    const uintptr_t owner = mem::ReadOr<uintptr_t>((uintptr_t)self + 0xC, 0);
    const uintptr_t ent = owner ? mem::ReadOr<uintptr_t>(owner + 0x5C, 0) : 0;
    const bool fired = out && mem::ReadOr<uint8_t>((uintptr_t)out, 0) != 0;
    for (Row& r : g_rows) {
        uintptr_t e = r.ent.load(std::memory_order_acquire);
        if (e == 0) {
            if (!r.ent.compare_exchange_strong(e, ent, std::memory_order_acq_rel) && e != ent) continue;
        } else if (e != ent) continue;
        r.calls[impl].fetch_add(1, std::memory_order_relaxed);
        if (fired) r.fired[impl].fetch_add(1, std::memory_order_relaxed);
        return;
    }
    s_full.fetch_add(1, std::memory_order_relaxed);
}

template <int I>
int __fastcall MyFire(void* self, void*, int a, int b, int c, int d, int e, uint8_t* out) {
    const int r = g_orig[I](self, a, b, c, d, e, out);
    Count(I, self, out);
    return r;
}

uint64_t g_lastUs = 0;
void Tick(void*, uint64_t nowUs) {
    if (nowUs - g_lastUs < 5000000) return;
    g_lastUs = nowUs;
    void* mine = sdk::naval::ship::PlayerShip();
    for (Row& r : g_rows) {
        const uintptr_t e = r.ent.load(std::memory_order_acquire);
        if (!e) continue;
        uint32_t c[3], f[3];
        for (int k = 0; k < 3; ++k) { c[k] = r.calls[k].load(std::memory_order_relaxed); f[k] = r.fired[k].load(std::memory_order_relaxed); }
        LOGI("[AiFire] ent %08X %s netId %08X side %u/%u side2 %u/%u targeted %u/%u (calls/fired) host %llu us\n", (unsigned)e,
             (void*)e == mine ? "ours" : "other", ships::NetIdOfHull((void*)e), c[0], f[0], c[1], f[1], c[2], f[2], (unsigned long long)net::HostNowUs());
    }
    if (s_full.load()) LOGI("[AiFire] table full: %u calls not counted\n", s_full.load());
}

}  // namespace

void Init() {
    if (!Cfg().logAiFire) return;
    static const uint8_t kSide[6] = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x1C };   // push ebp; mov ebp,esp; mov eax,[ebp+1Ch]
    static const uint8_t kAlign[6] = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08 };   // push ebx; mov ebx,esp; sub esp,8
    const bool a = hooks::FunctionHook("aifire", "side 1724940", 0x01724940, kSide, 6, (void*)&MyFire<0>, (void**)&g_orig[0]);
    const bool b = hooks::FunctionHook("aifire", "side2 1747BF0", 0x01747BF0, kSide, 6, (void*)&MyFire<1>, (void**)&g_orig[1]);
    const bool c = hooks::FunctionHook("aifire", "targeted 1724AE0", 0x01724AE0, kAlign, 6, (void*)&MyFire<2>, (void**)&g_orig[2]);
    LOGI("[AiFire] probe on: side %d side2 %d targeted %d (read-only counts of the group-volley implementations)\n", a ? 1 : 0, b ? 1 : 0, c ? 1 : 0);
    if (a || b || c) tick::Register("aifire", 249, &Tick);
}

}  // namespace v2::aifire

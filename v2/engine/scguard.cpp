// engine/scguard ([Coop] StatechartGuard, default 0; docs/v2/re/r6-statechart.md G1). Checked in IDA 2026-12-10:
// - sub_A01BA0 (0x00A01BA0): the statechart transition, thiscall ecx = machine, [esp+4] = the active state instance,
//   [esp+8] = the target descriptor, retn 8; prologue 55 8B EC 8B 45 08 (push ebp; mov ebp,esp; mov eax,[ebp+8]); reads
//   the instance's descriptor *(inst+4) at 0x00A01BAD and walks it (sub_9FF020 -> sub_9F93F0, the +0x24 parent chain that
//   faulted at 0x009F9444 in R6). Its eax on return is a leftover of freeing its temporary arrays: callers 0x009F9131,
//   0x009FDE55, 0x00A00791, 0x00A0126D get no result from it.
// - descriptors: ctor sub_9FDF50 writes vtable 0x025A508C (0x009FDF58) and the parent at +0x24 (0x009FDF5E); the
//   vtable's other data refs are 0x009FD3EA (sub_9FD3E0) and 0x009FDFBA. Not assumed: that they all live in .data
//   (spec-lifetime.md says so; >40 ctor call sites were not all read), so only the vtable and readability are checked.
// The guard checks the instance's descriptor and the target (each node 4-aligned, vtable 0x025A508C, a parent chain
// ending in 0 within 64 steps; SEH reads). A bad chain: the transition is skipped (the machine keeps its states: a leak,
// not a walk through garbage), counted, and the first 8 are logged with a dump. The report's repair step is not built
// (its arena-layout claims are not verified here).
#include "scguard.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/mem.h"

#include <windows.h>
#include <atomic>

namespace v2::engine::scguard {
namespace {

constexpr uint32_t kDescVt = 0x025A508Cu;
using TransFn = void*(__thiscall*)(void*, void*, void*);
TransFn g_orig = nullptr;
std::atomic<uint32_t> s_calls{0}, s_skipped{0};

// 0 good, else the step (1-based) whose node failed
int ChainBad(uintptr_t d) {
    for (int k = 1; k <= 64; ++k) {
        if ((d & 3) || mem::ReadOr<uint32_t>(d, 0) != kDescVt) return k;
        d = mem::ReadOr<uintptr_t>(d + 0x24, 1);   // unreadable -> 1: misaligned, fails the next step
        if (!d) return 0;
    }
    return 65;
}

void* __fastcall MyTrans(void* machine, void*, void* inst, void* target) {
    s_calls.fetch_add(1, std::memory_order_relaxed);
    const uintptr_t d = inst ? mem::ReadOr<uintptr_t>((uintptr_t)inst + 4, 0) : 0;
    const int bi = d ? ChainBad(d) : 1;
    const int bt = target ? ChainBad((uintptr_t)target) : 0;
    if (!bi && !bt) return g_orig(machine, inst, target);
    const uint32_t n = s_skipped.fetch_add(1, std::memory_order_relaxed);
    if (n < 8) {
        uint32_t m[25] = {}, s[8] = {};
        mem::Read(machine, m, sizeof(m));
        if (inst) mem::Read(inst, s, sizeof(s));
        LOGE("[SC] transition skipped: machine %p (vt %08X) inst %p desc %08X bad at step %d target %p bad at step %d tid %lu\n", machine, m[0], inst,
             (unsigned)d, bi, target, bt, GetCurrentThreadId());
        LOGE("[SC]   inst %08X %08X %08X %08X %08X %08X %08X %08X\n", s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7]);
        LOGE("[SC]   machine +00 %08X %08X %08X %08X %08X %08X %08X %08X +20 %08X %08X %08X %08X %08X %08X %08X %08X +40 %08X %08X %08X %08X %08X %08X %08X %08X\n",
             m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15], m[16], m[17], m[18], m[19], m[20], m[21], m[22], m[23]);
    }
    return nullptr;
}

}  // namespace

bool Install() {
    static const uint8_t kPro[6] = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08 };
    return hooks::FunctionHook("scguard", "transition A01BA0", 0x00A01BA0, kPro, sizeof(kPro), (void*)&MyTrans, (void**)&g_orig);
}

uint32_t Calls() { return s_calls.load(std::memory_order_relaxed); }
uint32_t Skipped() { return s_skipped.load(std::memory_order_relaxed); }

}  // namespace v2::engine::scguard

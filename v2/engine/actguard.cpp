#include "actguard.h"
#include "../core/hooks.h"

#include <atomic>

namespace v2::engine::actguard {
namespace {

uintptr_t g_resume = 0;                       // 0x00681AD0
uintptr_t g_default = 0x00681B75;             // the switch's default case (null tests on both targets)
volatile long g_hits = 0;
int g_mode = 1;
std::atomic<uint32_t> g_crash{0}, g_crashState[8] = {};

// Engine worker threads (R3): pure reads of the node the engine is about to read, atomics, no engine call, no log.
// 1 = send the node to the default case.
extern "C" int __cdecl ActGuardDecide(uintptr_t node, uint32_t v) {
    const uint32_t st = *(const volatile uint16_t*)(node + 0xFC) & 7u;
    const bool a = *(const volatile uint32_t*)(node + 0x114) != 0, b = *(const volatile uint32_t*)(node + 0x118) != 0;
    const bool w = (uint16_t)v != 0;
    bool crash = false;
    switch (st) {
        case 1: case 6: crash = !a || !b; break;
        case 2:         crash = !b; break;
        case 3:         crash = !a || (w && !b); break;
        case 4:         crash = w && (!a || !b); break;
        default:        break;
    }
    if (crash) { g_crash.fetch_add(1, std::memory_order_relaxed); g_crashState[st].fetch_add(1, std::memory_order_relaxed); }
    return g_mode == 2 ? (crash ? 1 : 0) : ((!b || (!a && st != 2)) ? 1 : 0);
}

__declspec(naked) void Detour() {
    __asm {
        push dword ptr [ebp - 4]           // v (word; the high half is ignored)
        push esi                           // the node
        call ActGuardDecide
        add  esp, 8
        test eax, eax
        jnz  skip
        movzx eax, word ptr [esi + 0FCh]   // the stolen instruction (0x00681AC9)
        jmp  dword ptr [g_resume]
    skip:
        lock inc dword ptr [g_hits]
        mov  edi, [ebp + 10h]              // 0x00681AD0, which every case runs before the switch
        jmp  dword ptr [g_default]
    }
}

}  // namespace

bool Install(int mode) {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    g_mode = mode == 2 ? 2 : 1;
    static const uint8_t kBytes[7] = { 0x0F, 0xB7, 0x86, 0xFC, 0x00, 0x00, 0x00 };   // movzx eax, word ptr [esi+0FCh]
    s_done = hooks::JmpDetour("actguard", "ActionNullGuard AnimNode_Dispatch switch 681AC9", 0x00681AC9, kBytes, sizeof(kBytes),
                              (void*)&Detour, &g_resume) ? 1 : 0;
    return s_done == 1;
}

uint32_t Hits() { return (uint32_t)g_hits; }

Counts Get() {
    Counts c{ (uint32_t)g_hits, g_crash.load(std::memory_order_relaxed), {} };
    for (int i = 0; i < 8; ++i) c.byState[i] = g_crashState[i].load(std::memory_order_relaxed);
    return c;
}

}  // namespace v2::engine::actguard

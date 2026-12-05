#include "actguard.h"
#include "../core/hooks.h"

namespace v2::engine::actguard {
namespace {

uintptr_t g_resume = 0;                       // 0x00681AD0
uintptr_t g_default = 0x00681B75;             // the switch's default case (null tests on both targets)
volatile long g_hits = 0;

__declspec(naked) void Detour() {
    __asm {
        cmp  dword ptr [esi + 118h], 0
        jz   skip
        cmp  dword ptr [esi + 114h], 0
        jnz  run
        movzx eax, word ptr [esi + 0FCh]
        and  eax, 7
        cmp  eax, 2                        // state 2 tests +0x114 itself
        jz   run
    skip:
        lock inc dword ptr [g_hits]
        mov  edi, [ebp + 10h]              // 0x00681AD0, which every case runs before the switch
        jmp  dword ptr [g_default]
    run:
        movzx eax, word ptr [esi + 0FCh]   // the stolen instruction (0x00681AC9)
        jmp  dword ptr [g_resume]
    }
}

}  // namespace

bool Install() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kBytes[7] = { 0x0F, 0xB7, 0x86, 0xFC, 0x00, 0x00, 0x00 };   // movzx eax, word ptr [esi+0FCh]
    s_done = hooks::JmpDetour("actguard", "ActionNullGuard AnimNode_Dispatch switch 681AC9", 0x00681AC9, kBytes, sizeof(kBytes),
                              (void*)&Detour, &g_resume) ? 1 : 0;
    return s_done == 1;
}

uint32_t Hits() { return (uint32_t)g_hits; }

}  // namespace v2::engine::actguard

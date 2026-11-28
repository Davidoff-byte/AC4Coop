#include "sense.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <atomic>

namespace v2::engine::sense {
namespace {

constexpr uintptr_t kVtLo = 0x01E3A000u, kVtHi = 0x02743000u;   // .idata + .rdata (IDA segments)

void* g_orig = nullptr;
std::atomic<uint32_t> g_skipped{0}, g_lastBad{0};

// Engine threads (R3): pure reads and atomics only.
int __cdecl OwnerBad(uintptr_t self) {
    uint32_t e = 0, vt = 0;
    const bool bad = !mem::Read(self + 0x78, &e) || e < 0x10000u || e >= 0x7FFF0000u || !mem::Read(e, &vt) ||
                     vt < kVtLo || vt >= kVtHi;
    if (bad) { g_skipped.fetch_add(1, std::memory_order_relaxed); g_lastBad.store(e, std::memory_order_relaxed); }
    return bad ? 1 : 0;
}

// sub_101CAA0 entry: ecx = the perception object. Bad owner -> return false (al = 0, retn 4); else the original.
__declspec(naked) void Detour() {
    __asm {
        pushad
        push ecx
        call OwnerBad
        add  esp, 4
        test eax, eax
        popad
        jnz  skip
        jmp  dword ptr [g_orig]
    skip:
        xor  al, al
        ret  4
    }
}

}  // namespace

bool InstallOwnerGuard() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kPrologue[5] = { 0x55, 0x8B, 0xEC, 0x53, 0x57 };   // push ebp; mov ebp,esp; push ebx; push edi
    s_done = hooks::FunctionHook("sense", "SightCheckGate", 0x0101CAA0, kPrologue, sizeof(kPrologue), (void*)&Detour,
                                 &g_orig) ? 1 : 0;
    return s_done == 1;
}

uint32_t Skipped() { return g_skipped.load(); }
uint32_t LastBadOwner() { return g_lastBad.load(); }

}  // namespace v2::engine::sense

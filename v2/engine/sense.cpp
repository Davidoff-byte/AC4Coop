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

uintptr_t g_navResume = 0;
volatile long g_navHits = 0;

__declspec(naked) void NavDetour() {
    __asm {
        mov  ecx, [esi + 84h]      // the stolen instruction
        test ecx, ecx
        jz   bad
        cmp  dword ptr [ecx + 14h], 0
        jz   bad
        jmp  dword ptr [g_navResume]
    bad:
        lock inc dword ptr [g_navHits]
        xor  al, al                // sub_1780610's own early exit (0x01780640)
        pop  esi
        pop  ebp
        ret  10h
    }
}

// [Coop] SightOwnerRecheck (S-assassin M1, 2026-12-07, host crash ctx 16056_1: read fault eip 0x006F5F7E data 0xE7,
// sub_6F5F70(-1) <- sub_133BCE0 <- sub_133F010 <- sub_188F030 <- 0x010390D8): sub_1039070 reads the owner [esi+0x78] again
// at 0x010390CB, after the gate at 0x010390B0 passed it (senseSkipped=0), and it had become 0xFFFFFFFF. UNVERIFIED which
// thread changed it. A bad owner here takes the gate's own skip path: the 12 bytes of sub_1895290's arguments
// (0x010390C0-0x010390C5; the caller frees them at 0x010390F4 with sub_188F030's 8) are dropped first, then loc_10392C2.
uintptr_t g_recheckResume = 0;
volatile long g_recheckHits = 0;

__declspec(naked) void RecheckDetour() {
    __asm {
        mov  eax, [esi + 78h]      // stolen: mov eax,[esi+78h]; push eax; lea ecx,[ebp-30h] (0x010390CB, 7 bytes)
        cmp  eax, 10000h
        jb   bad
        cmp  eax, 7FFF0000h
        jae  bad
        push eax
        lea  ecx, [ebp - 30h]
        jmp  dword ptr [g_recheckResume]
    bad:
        lock inc dword ptr [g_recheckHits]
        add  esp, 0Ch
        push 010392C2h             // loc_10392C2: mov edi,[ebx+8] (the skip path of the jz at 0x010390B7)
        ret
    }
}

}  // namespace

bool InstallOwnerRecheck() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kBytes[7] = { 0x8B, 0x46, 0x78, 0x50, 0x8D, 0x4D, 0xD0 };   // IDA get_bytes 0x010390CB
    s_done = hooks::JmpDetour("sense", "SightOwnerRecheck", 0x010390CB, kBytes, sizeof(kBytes), (void*)&RecheckDetour,
                              &g_recheckResume) ? 1 : 0;
    return s_done == 1;
}

uint32_t RecheckHits() { return (uint32_t)g_recheckHits; }

bool InstallNavNullGuard() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kBytes[6] = { 0x8B, 0x8E, 0x84, 0x00, 0x00, 0x00 };   // mov ecx,[esi+84h] at 0x01780647
    s_done = hooks::JmpDetour("sense", "NavNullGuard", 0x01780647, kBytes, sizeof(kBytes), (void*)&NavDetour, &g_navResume) ? 1 : 0;
    return s_done == 1;
}

uint32_t NavNullHits() { return (uint32_t)g_navHits; }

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

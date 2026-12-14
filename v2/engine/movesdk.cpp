// engine/movesdk: see movesdk.h. Entry VAs are written as literals at each call so tools/spine_gate.py sees every engine
// call (units 01793650, 00A011D0, 0179CDF0, 01D51690, 01CB91B0); Gate() proves each literal against the loaded image
// before any of them can run. The signatures verify, they do not relocate: BuildGate already pins one exe, and a
// mismatch turns the SDK off rather than guessing a new address.
#include "movesdk.h"
#include "movesdk_sigs.h"
#include "sigscan.h"
#include "../core/log.h"
#include "../core/mem.h"

#include <windows.h>

namespace v2::engine::movesdk {
namespace {

volatile LONG g_ready = 0;
volatile LONG g_starts = 0, g_locates = 0, g_calls = 0, g_skips = 0, g_ground = 0, g_notReady = 0;

// Executable sections of the main module, from its PE headers in memory.
struct Range { const uint8_t* p; size_t n; };
int CodeRanges(Range* out, int max) {
    const uint8_t* base = (const uint8_t*)GetModuleHandleW(nullptr);
    auto* dos = (const IMAGE_DOS_HEADER*)base;
    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    auto* nt = (const IMAGE_NT_HEADERS32*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    int n = 0;
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections && n < max; ++i, ++s)
        if (s->Characteristics & IMAGE_SCN_MEM_EXECUTE) out[n++] = { base + s->VirtualAddress, (size_t)s->Misc.VirtualSize };
    return n;
}

bool CheckEntry(const EntrySig& e, const Range* code, int ncode) {
    const sig::Pattern p = sig::Parse(e.pattern);
    if (!p.ok) { LOGE("[MoveSDK] %-18s pattern does not parse\n", e.name); return false; }
    uint8_t buf[sig::kMaxSig];
    const bool at = mem::Read((const void*)e.va, buf, p.len) && sig::MatchAt(buf, p);
    int hits = 0; uintptr_t first = 0;
    if (e.unique) {
        for (int i = 0; i < ncode && hits < 2; ++i) {
            size_t off = 0;
            const int h = sig::Find(code[i].p, code[i].n, p, &off);
            if (h && !hits) first = (uintptr_t)code[i].p + off;
            hits += h;
        }
    }
    const bool ok = at && (!e.unique || (hits == 1 && first == e.va));
    LOGI("[MoveSDK] %-18s %08X len=%u at_va=%d hits=%d%s -> %s\n", e.name, (unsigned)e.va, (unsigned)p.len, at ? 1 : 0,
         hits, e.unique ? " (unique)" : "", ok ? "ok" : "FAIL");
    return ok;
}

bool CheckSlot(const SlotSig& s) {
    const uint32_t got = mem::ReadOr<uint32_t>(s.vtable + 4u * s.slot, 0u);
    const bool ok = got == kEntries[s.entry].va;
    LOGI("[MoveSDK] %-18s %08X[%u] = %08X -> %s\n", s.name, (unsigned)s.vtable, s.slot, got, ok ? "ok" : "FAIL");
    return ok;
}

bool On() {
    if (g_ready) return true;
    InterlockedIncrement(&g_notReady);
    return false;
}

// Both crash guards of v1 (puppet_stim.cpp:285-293, phase1.cpp:2659-2671) on the service's nav context.
bool NavContextAlive(uintptr_t svc, bool needObj) {
    uint32_t nctx = 0, n4 = 0, h40 = 0;
    if (!mem::Read(svc + 0x84, &nctx) || !nctx || !mem::Read(nctx + 4, &n4) || !n4 || !mem::Read(n4 + 0x40, &h40) || !h40)
        return false;
    if (needObj) {
        uint32_t obj = 0, c8 = 0;
        if (!mem::Read(nctx + 0xC, &obj) || !obj || !mem::Read(obj + 0xC8, &c8) || !c8) return false;
    }
    return true;
}

}  // namespace

bool Gate() {
    Range code[8];
    const int ncode = CodeRanges(code, 8);
    int fails = ncode ? 0 : 1;
    if (!ncode) LOGE("[MoveSDK] no executable section found in the main module\n");
    for (const EntrySig& e : kEntries) fails += !CheckEntry(e, code, ncode);
    for (const SlotSig& s : kSlots) fails += !CheckSlot(s);
    InterlockedExchange(&g_ready, fails == 0 ? 1 : 0);
    LOGI("[MoveSDK] gate %s (%u entries, %u slots, %d failed)\n", fails ? "FAIL: SDK off" : "ok",
         (unsigned)kEntryCount, (unsigned)(sizeof(kSlots) / sizeof(kSlots[0])), fails);
    return fails == 0;
}

bool Ready() { return g_ready != 0; }

void* NavService(void* entity) {
    uint32_t aic = 0, svc = 0;
    if (!entity || !mem::Read((uintptr_t)entity + 0xE8, &aic) || !aic || !mem::Read(aic + 0x94, &svc) || !svc) return nullptr;
    return mem::Vtable((const void*)(uintptr_t)svc) == kNavSvcVt ? (void*)(uintptr_t)svc : nullptr;
}

int NavStart(void* svc) {
    if (!On()) return kNotReady;
    if (!svc || mem::Vtable(svc) != kNavSvcVt) return kNoTarget;
    uint16_t started = 0xFFFF; uint32_t owner = 1;
    if (!mem::Read((uintptr_t)svc + 0xA, &started) || !mem::Read((uintptr_t)svc + 0x88, &owner)) return kNoTarget;
    if (started != 0 || owner != 0) return kSkipped;
    ((int(__thiscall*)(void*))0x00A011D0u)(svc);
    InterlockedIncrement(&g_starts);
    return kDone;
}

int NavLocate(void* svc) {
    if (!On()) return kNotReady;
    if (!svc || mem::Vtable(svc) != kNavSvcVt) return kNoTarget;
    if (!NavContextAlive((uintptr_t)svc, false)) { InterlockedIncrement(&g_skips); return kSkipped; }
    ((void(__thiscall*)(void*))0x0179CDF0u)(svc);
    InterlockedIncrement(&g_locates);
    return kDone;
}

int NavigateTo(void* svc, const Vec4& pos, Speed speed, const Vec4& dir, int* engineRet) {
    if (!On()) return kNotReady;
    if (!svc || mem::Vtable(svc) != kNavSvcVt) return kNoTarget;
    if (!NavContextAlive((uintptr_t)svc, true)) { InterlockedIncrement(&g_skips); return kSkipped; }
    alignas(16) Vec4 p = pos, d = dir;
    p.w = 1.0f; d.w = 0.0f;
    // thiscall, retn 30h (0x01793783): (Vec4* pos, NavigationSpeed, bool, bool, float, bool, Vec4* dir, Entity*, float,
    // NavigationContextID, float, float). Template of the engine caller 0x01282FD0, as v1 phase1.cpp:2680.
    typedef int(__thiscall * NavTo_t)(void*, const Vec4*, int, int, int, float, int, const Vec4*, void*, float, int, float,
                                      float);
    const int r = ((NavTo_t)0x01793650u)(svc, &p, (int)speed, 0, 1, 0.5f, 0, &d, nullptr, 0.985f, -1, 4.5f, 1.0f);
    if (engineRet) *engineRet = r;
    InterlockedIncrement(&g_calls);
    return kDone;
}

void* GroundInterface(void* human) {
    uint32_t hg = 0;
    if (!human || !mem::Read((uintptr_t)human + 0x720, &hg) || !hg) return nullptr;
    if (mem::Vtable((const void*)(uintptr_t)hg) != kHumanGroundVt) return nullptr;
    if (mem::ReadOr<uint32_t>(hg + 0x10, 0u) != kIHumanGroundVt) return nullptr;
    return (void*)(uintptr_t)(hg + 0x10);
}

int GroundIntent(void* ihg, const Vec4& dir, float ratio) {
    if (!On()) return kNotReady;
    if (!ihg || mem::Vtable(ihg) != kIHumanGroundVt) return kNoTarget;
    if (!(ratio >= 0.0f)) ratio = 0.0f;   // also catches NaN
    if (ratio > 1.0f) ratio = 1.0f;
    alignas(16) Vec4 d = dir;            // SetDirection's callee stores with movaps: 16-byte aligned
    d.w = 0.0f;
    ((void(__thiscall*)(void*, float))0x01D51690u)(ihg, ratio);
    ((void(__thiscall*)(void*, const Vec4*))0x01CB91B0u)(ihg, &d);
    InterlockedIncrement(&g_ground);
    return kDone;
}

Stats Counters() {
    return { (uint32_t)g_starts, (uint32_t)g_locates, (uint32_t)g_calls, (uint32_t)g_skips, (uint32_t)g_ground,
             (uint32_t)g_notReady };
}

}  // namespace v2::engine::movesdk

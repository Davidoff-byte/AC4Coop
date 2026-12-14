// engine/coopclass: see coopclass.h. Entry VAs are written as literals at each call so tools/spine_gate.py sees every
// engine call (units 016FA7D0, 01C9B7D0); Gate() proves each literal against the loaded image before a class is built.
#include "coopclass.h"
#include "coopclass_sigs.h"
#include "sigscan.h"
#include "../core/log.h"
#include "../core/mem.h"

#include <windows.h>

namespace v2::engine::coopclass {
namespace {

volatile LONG g_ready = 0, g_enabled = 0;
volatile LONG g_adopts = 0, g_already = 0, g_refused = 0, g_releases = 0, g_updates[kKinds] = {};
UpdateFn g_update = nullptr;

// The class vtables: [vt[-1], slot 0 .. slot n-1]. Never freed (a body may hold one until its destructor).
uint32_t g_humanTable[1 + kHumanSlots];
uint32_t g_animalTable[1 + kAnimalSlots];
uint32_t g_classVt[kKinds] = {};                        // g_humanTable + 1, g_animalTable + 1 once built
const uint32_t kBaseVt[kKinds] = { (uint32_t)kHumanVt, (uint32_t)kAnimalVt };

void Dispatch(void* self, int kind) {
    InterlockedIncrement(&g_updates[kind]);
    if (const UpdateFn fn = g_update) fn(self, kind);
}

// CoopHuman::Update (slot 14): the engine's Human update, then the body's co-op work. thiscall, no stack args.
void __fastcall HumanUpdate(void* self, void*) {
    ((void(__thiscall*)(void*))0x016FA7D0u)(self);
    Dispatch(self, kHuman);
}
// CoopAnimal::Update (slot 14): the engine's AnimalActor update, then the body's co-op work.
void __fastcall AnimalUpdate(void* self, void*) {
    ((void(__thiscall*)(void*))0x01C9B7D0u)(self);
    Dispatch(self, kAnimal);
}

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
bool InCode(uint32_t va, const Range* code, int ncode) {
    for (int i = 0; i < ncode; ++i)
        if (va >= (uintptr_t)code[i].p && va < (uintptr_t)code[i].p + code[i].n) return true;
    return false;
}

bool CheckEntry(const EntrySig& e, const Range* code, int ncode) {
    const sig::Pattern p = sig::Parse(e.pattern);
    if (!p.ok) { LOGE("[CoopClass] %-16s pattern does not parse\n", e.name); return false; }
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
    LOGI("[CoopClass] %-16s %08X len=%u at_va=%d hits=%d%s -> %s\n", e.name, (unsigned)e.va, (unsigned)p.len, at ? 1 : 0,
         hits, e.unique ? " (unique)" : "", ok ? "ok" : "FAIL");
    return ok;
}

bool CheckSlot(const SlotSig& s) {
    const uint32_t got = mem::ReadOr<uint32_t>(s.vtable + 4u * s.slot, 0u);
    const bool ok = got == kEntries[s.entry].va;
    LOGI("[CoopClass] %-16s %08X[%u] = %08X -> %s\n", s.name, (unsigned)s.vtable, s.slot, got, ok ? "ok" : "FAIL");
    return ok;
}

// The base table is `slots` code pointers long and the dword after it is not code (the table's end, as read in IDA).
bool CheckTable(const char* name, uintptr_t vt, unsigned slots, const Range* code, int ncode) {
    unsigned bad = 0;
    for (unsigned i = 0; i < slots; ++i) bad += !InCode(mem::ReadOr<uint32_t>(vt + 4u * i, 0u), code, ncode);
    const bool endOk = !InCode(mem::ReadOr<uint32_t>(vt + 4u * slots, 0u), code, ncode);
    const bool ok = bad == 0 && endOk;
    LOGI("[CoopClass] %-16s %08X %u slots, %u not code, end %s -> %s\n", name, (unsigned)vt, slots, bad,
         endOk ? "ok" : "is code (longer table?)", ok ? "ok" : "FAIL");
    return ok;
}

}  // namespace

bool Gate() {
    Range code[8];
    const int ncode = CodeRanges(code, 8);
    int fails = ncode ? 0 : 1;
    if (!ncode) LOGE("[CoopClass] no executable section found in the main module\n");
    for (const EntrySig& e : kEntries) fails += !CheckEntry(e, code, ncode);
    for (const SlotSig& s : kSlots) fails += !CheckSlot(s);
    fails += !CheckTable("Human", kHumanVt, kHumanSlots, code, ncode);
    fails += !CheckTable("AnimalActor", kAnimalVt, kAnimalSlots, code, ncode);
    if (fails == 0) {
        g_classVt[kHuman] = (uint32_t)(uintptr_t)BuildVtable((const uint32_t*)kHumanVt, kHumanSlots, kUpdateSlot,
                                                             (uint32_t)(uintptr_t)&HumanUpdate, g_humanTable);
        g_classVt[kAnimal] = (uint32_t)(uintptr_t)BuildVtable((const uint32_t*)kAnimalVt, kAnimalSlots, kUpdateSlot,
                                                              (uint32_t)(uintptr_t)&AnimalUpdate, g_animalTable);
    }
    InterlockedExchange(&g_ready, fails == 0 ? 1 : 0);
    LOGI("[CoopClass] gate %s (%u entries, %u slots, 2 tables, %d failed)%s\n", fails ? "FAIL: classes off" : "ok",
         (unsigned)kEntryCount, (unsigned)(sizeof(kSlots) / sizeof(kSlots[0])), fails,
         fails ? "" : ": CoopHuman, CoopAnimal built");
    return fails == 0;
}

bool Ready() { return g_ready != 0; }
void Enable(bool on) { InterlockedExchange(&g_enabled, on ? 1 : 0); }
bool Enabled() { return g_ready && g_enabled; }
void SetUpdate(UpdateFn fn) { g_update = fn; }

int KindOf(const void* actor) {
    if (!actor || !g_ready) return -1;
    const uint32_t vt = *(const uint32_t*)actor;
    for (int k = 0; k < kKinds; ++k)
        if (vt == g_classVt[k]) return k;
    return -1;
}

bool Adopt(void* actor) {
    if (!actor || !Enabled()) return false;
    uint32_t vt = 0;
    if (!mem::Read((uintptr_t)actor, &vt)) { InterlockedIncrement(&g_refused); return false; }
    for (int k = 0; k < kKinds; ++k) {
        if (vt == g_classVt[k]) { InterlockedIncrement(&g_already); return true; }
        if (vt == kBaseVt[k]) {
            if (SwapVptr(actor, kBaseVt[k], g_classVt[k])) { InterlockedIncrement(&g_adopts); return true; }
            InterlockedIncrement(&g_refused);   // changed under us (the destructor ran): leave it
            return false;
        }
    }
    InterlockedIncrement(&g_refused);   // not a plain Human / AnimalActor (a subclass, or another mod's table)
    return false;
}

bool Release(void* actor) {
    if (!actor || !g_ready) return false;
    uint32_t vt = 0;
    if (!mem::Read((uintptr_t)actor, &vt)) return false;   // unreadable: never CAS into it
    for (int k = 0; k < kKinds; ++k) {
        if (g_classVt[k] && vt == g_classVt[k] && SwapVptr(actor, g_classVt[k], kBaseVt[k])) { InterlockedIncrement(&g_releases); return true; }
    }
    return false;
}

const char* ClassName(int kind) { return kind == kHuman ? "CoopHuman" : kind == kAnimal ? "CoopAnimal" : "?"; }

Stats Counters() {
    Stats s{};
    s.adopts = (uint32_t)g_adopts; s.already = (uint32_t)g_already; s.refused = (uint32_t)g_refused;
    s.releases = (uint32_t)g_releases;
    for (int k = 0; k < kKinds; ++k) s.updates[k] = (uint32_t)g_updates[k];
    return s;
}

}  // namespace v2::engine::coopclass

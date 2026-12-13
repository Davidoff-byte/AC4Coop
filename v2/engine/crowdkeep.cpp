#include "crowdkeep.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/mem.h"
#include <windows.h>
#include <atomic>
#include <cstring>

namespace v2::engine::crowdkeep {
namespace {
constexpr uintptr_t kDespawnVa   = 0x0195F160;   // CrowdHerder: unspawn one member record (IDA SP)
constexpr uintptr_t kRetFalseVa  = 0x0169EB60;   // `xor al,al; ret` - vt[15] on the AI classes above
constexpr int       kSlot        = 15;
constexpr int       kCopySlots   = 160;          // slots copied per vtable (only slots the class has are ever called)
constexpr int       kMaxVt       = 16;
constexpr int       kMaxBodies   = 320;

using DespawnFn = void(__thiscall*)(void*, void*);
DespawnFn g_despawn = nullptr;
bool g_keep = false;

std::atomic<void*> g_bodies[kMaxBodies];         // paired bodies, read by the observer on the herder's thread
std::atomic<int>   g_nBodies{0};
std::atomic<uint32_t> g_despawns{0}, g_lost{0};
uint32_t g_kept = 0, g_noSeam = 0, g_restored = 0, g_restoreSkipped = 0;

struct VtCopy { uintptr_t orig; uintptr_t* copy; };
VtCopy g_vt[kMaxVt]; int g_nVt = 0;
struct Kept { void* ent; void* ai; uintptr_t orig; uintptr_t copy; };
Kept g_k[kMaxBodies]; int g_nK = 0;
uint32_t g_gen = 0;

bool __fastcall KeepTrue(void*) { return true; }   // ecx = this, no stack args: the same convention as 0x0169EB60

void __fastcall DespawnDetour(void* herder, void*, void* rec) {
    g_despawns.fetch_add(1, std::memory_order_relaxed);
    uint32_t r[2];
    if (rec && mem::Read(rec, r, sizeof(r)) && r[0]) {
        uint32_t req[10];
        if (mem::Read((const void*)(uintptr_t)r[0], req, sizeof(req)) && req[9] == 1 && (req[8] == 4 || req[8] == 5)) {
            void* ent = mem::HandleObject((const void*)(uintptr_t)r[1]);
            const int n = g_nBodies.load(std::memory_order_acquire);
            for (int i = 0; ent && i < n; ++i)
                if (g_bodies[i].load(std::memory_order_relaxed) == ent) { g_lost.fetch_add(1, std::memory_order_relaxed); break; }
        }
    }
    g_despawn(herder, rec);
}

void* AiOf(void* ent) {   // sub_6F5F70: entity+0xE8 -> +0x1C
    const uint32_t c = mem::ReadOr<uint32_t>((uintptr_t)ent + 0xE8, 0u);
    return c ? (void*)(uintptr_t)mem::ReadOr<uint32_t>(c + 0x1C, 0u) : nullptr;
}

uintptr_t CopyFor(uintptr_t vt) {
    for (int i = 0; i < g_nVt; ++i) if (g_vt[i].orig == vt) return (uintptr_t)g_vt[i].copy;
    if (g_nVt >= kMaxVt) return 0;
    uintptr_t* c = (uintptr_t*)VirtualAlloc(nullptr, sizeof(uintptr_t) * kCopySlots, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!c) return 0;
    for (int s = 0; s < kCopySlots; ++s) {
        uintptr_t v = 0;
        if (!mem::Read(vt + 4u * s, &v)) break;
        c[s] = v;
    }
    c[kSlot] = (uintptr_t)&KeepTrue;
    g_vt[g_nVt++] = VtCopy{ vt, c };
    LOGI("[Civ] keep: vtable %08X copied (slot 15 -> keep)\n", (unsigned)vt);
    return (uintptr_t)c;
}

void Restore(const Kept& k) {
    if (!mem::Readable(k.ai, 4)) { ++g_restoreSkipped; return; }
    LONG prev = InterlockedCompareExchange((volatile LONG*)k.ai, (LONG)k.orig, (LONG)k.copy);
    if ((uintptr_t)prev == k.copy) ++g_restored; else ++g_restoreSkipped;   // freed or rebuilt: not ours any more
}
}  // namespace

bool Install(bool keep) {
    static const uint8_t kRetFalse[] = { 0x32, 0xC0, 0xC3 };
    uint8_t now[3] = {};
    g_keep = keep && mem::Read((const void*)kRetFalseVa, now, sizeof(now)) && !memcmp(now, kRetFalse, sizeof(now));
    // push ebp; mov ebp, esp; push ecx; push ebx; mov ebx, [ebp+8] (8 bytes, no relative operand)
    static const uint8_t kPro[] = { 0x55, 0x8B, 0xEC, 0x51, 0x53, 0x8B, 0x5D, 0x08 };
    const bool ok = hooks::FunctionHook("crowdkeep", "CrowdMemberDespawn", kDespawnVa, kPro, sizeof(kPro), (void*)&DespawnDetour, (void**)&g_despawn);
    LOGI("[Civ] crowd keep: observer %s, CivKeepPaired %s\n", ok ? "hooked" : "REFUSED (bytes differ)",
         keep ? (g_keep ? "on (vt[15] 0x0169EB60 checked)" : "REFUSED (0x0169EB60 bytes differ)") : "off");
    return ok;
}

void SetPaired(void* const* ents, int n, uint32_t worldGen) {
    if (n > kMaxBodies) n = kMaxBodies;
    if (worldGen != g_gen) { g_gen = worldGen; g_nK = 0; }   // a load: the bodies (and their AI) are gone
    // Observer list: shrink first, then fill, then publish the count.
    g_nBodies.store(0, std::memory_order_release);
    for (int i = 0; i < n; ++i) g_bodies[i].store(ents[i], std::memory_order_relaxed);
    g_nBodies.store(n, std::memory_order_release);
    if (!g_keep) return;
    // Unkeep the ones no longer paired.
    int m = 0;
    for (int i = 0; i < g_nK; ++i) {
        bool still = false;
        for (int j = 0; j < n && !still; ++j) still = ents[j] == g_k[i].ent;
        if (still && AiOf(g_k[i].ent) == g_k[i].ai) { g_k[m++] = g_k[i]; continue; }
        Restore(g_k[i]);
    }
    g_nK = m;
    // Keep the new ones.
    for (int j = 0; j < n && g_nK < kMaxBodies; ++j) {
        bool have = false;
        for (int i = 0; i < g_nK && !have; ++i) have = g_k[i].ent == ents[j];
        if (have) continue;
        void* ai = AiOf(ents[j]);
        const uintptr_t vt = ai ? mem::Vtable(ai) : 0;
        uintptr_t s15 = 0;
        if (!vt || !mem::Read(vt + 4u * kSlot, &s15) || s15 != kRetFalseVa) { ++g_noSeam; continue; }
        const uintptr_t copy = CopyFor(vt);
        if (!copy) { ++g_noSeam; continue; }
        if ((uintptr_t)InterlockedCompareExchange((volatile LONG*)ai, (LONG)copy, (LONG)vt) != vt) { ++g_noSeam; continue; }
        g_k[g_nK++] = Kept{ ents[j], ai, vt, copy };
        ++g_kept;
    }
}

Stats Get() {
    return Stats{ g_despawns.load(), g_lost.load(), g_kept, (uint32_t)g_nK, g_noSeam, g_restored, g_restoreSkipped, (uint32_t)g_nVt };
}

}  // namespace v2::engine::crowdkeep

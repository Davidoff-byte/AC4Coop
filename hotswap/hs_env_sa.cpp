// hs_env for the standalone AC4Hotswap.asi: the same engine calls the co-op code makes (v2/engine/puppet.cpp Held,
// npc.cpp HandleOf / Alive, scimitar HandleManager / LoadingThread / PlayerProgression), copied without the v2 runtime.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdarg>
#include <cstring>
#include "hs_env.h"
#include "hs_game.h"
#include "../v2/core/mem.h"   // header-only SEH-guarded reads
namespace mem = v2::mem;
extern char g_hsDir[MAX_PATH];   // hs_main.cpp: the plugin folder

namespace hsenv {
void HostLog(int, const char*, ...) {}   // hs::LogLine already writes plugins\AC4Hotswap.log
const char* Dir() { return g_hsDir; }

bool HookFunction(const char* name, uintptr_t va, const uint8_t* expect, size_t len, void* detour, void** original) {
    if (len < 5 || len > 16 || memcmp((const void*)va, expect, len) != 0) {
        const uint8_t* p = (const uint8_t*)va;
        hs::LogLine("hook %s at %08X refused: bytes %02X %02X %02X %02X %02X differ (another mod?)", name, (unsigned)va, p[0], p[1], p[2], p[3], p[4]);
        return false;
    }
    uint8_t* t = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!t) return false;
    memcpy(t, expect, len);   // position-independent stolen bytes (checked above)
    t[len] = 0xE9; *(int32_t*)(t + len + 1) = (int32_t)((va + len) - ((uintptr_t)t + len + 5));
    FlushInstructionCache(GetCurrentProcess(), t, 32);
    *original = t;
    DWORD old;
    if (!VirtualProtect((void*)va, len, PAGE_EXECUTE_READWRITE, &old)) return false;
    uint8_t* p = (uint8_t*)va;
    p[0] = 0xE9; *(int32_t*)(p + 1) = (int32_t)((uintptr_t)detour - (va + 5));
    for (size_t i = 5; i < len; ++i) p[i] = 0x90;
    VirtualProtect((void*)va, len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)va, len);
    hs::LogLine("hook %s at %08X placed", name, (unsigned)va);
    return true;
}

namespace {
constexpr int kSlots = 32;
uint64_t g_id[kSlots]; void* g_slot[kSlots]; bool g_asked[kSlots]; int g_n = 0;
// HandleManager::CreateReference 0x00A0BE50 thiscall(0x04DD5FA0, uint64 id, void* mem)
using CreateRefFn = void*(__thiscall*)(void*, uint64_t, void*);
// LoadingThread::AddLoadTask 0x00A2A6C0 cdecl(prio, stream, c, uint64 id, HC** slot, 0, 0, 0, 0, char 0); the builder ask of
// v2 puppet.cpp Held (s17 loaded a partner outfit builder this way). stream = sub_A3FB90() = [0x027F6CE0], c = sub_A3FBA0().
using AddLoadFn = char(__cdecl*)(int, int, int, uint64_t, int, int, int, int, int, char);
using IntFn = int(__cdecl*)();
}
void* const* HeldResource(uint64_t id, uint32_t vt, bool ask, bool* asked) {
    if (!id) return nullptr;
    int k = -1;
    for (int i = 0; i < g_n; ++i) if (g_id[i] == id) { k = i; break; }
    if (k < 0) {
        if (g_n == kSlots) return nullptr;
        void* ref = nullptr;
        __try { ref = ((CreateRefFn)0x00A0BE50)((void*)0x04DD5FA0, id, nullptr); } __except (EXCEPTION_EXECUTE_HANDLER) { ref = nullptr; }
        if (!ref) return nullptr;
        k = g_n++; g_id[k] = id; g_slot[k] = ref; g_asked[k] = false;
        return nullptr;   // never used in the frame the reference is taken (as v2 Held)
    }
    void* o = mem::HandleObject(g_slot[k]);
    if (o && mem::Readable(o, 8) && (vt == 0 || mem::Vtable(o) == vt)) return (void* const*)&g_slot[k];
    if (!ask || vt != 0x01E57790u || g_asked[k]) return nullptr;   // builders only, once (as v2 Held without [Dev] LoadAsk)
    g_asked[k] = true;
    __try {
        const int c = ((IntFn)0x00A3FBA0)();
        const int stream = ((IntFn)0x00A3FB90)();
        ((AddLoadFn)0x00A2A6C0)(0, stream, c, id, (int)&g_slot[k], 0, 0, 0, 0, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    if (asked) *asked = true;
    return nullptr;
}
uint64_t OwnBuilderId() {
    const uint32_t hc = mem::ReadOr<uint32_t>(0x04DEEF94, 0u);
    uint64_t id = 0;
    if (hc) mem::Read((const void*)(uintptr_t)(hc + 0xC), &id, sizeof id);
    return id;
}
bool Alive(void* ent) {
    uint32_t h = 0;
    if (!ent || !mem::Read((const char*)ent + 0xC8, &h, sizeof h) || !h || h == 0x04DD5F8Cu) return false;
    if (mem::HandleObject((const void*)(uintptr_t)h) != ent) return false;
    return mem::ReadOr<uint32_t>((uintptr_t)ent + 0x60, 0u) != 0;
}
uint32_t PlayerSwaps() { return 0; }
void* PlayerHuman() { return nullptr; }
}  // namespace hsenv

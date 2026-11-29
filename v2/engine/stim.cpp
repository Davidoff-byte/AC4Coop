#include "stim.h"
#include "../core/hooks.h"
#include "../core/mem.h"
#include "scimitar/Entity.h"

#include <windows.h>
#include <cmath>

namespace v2::engine::stim {
namespace {

typedef void* (__cdecl* NewEvent_t)();
typedef int   (__thiscall* Post_t)(void* ev, void* receiver);
typedef int   (__thiscall* Release_t)(void* pool, void* handle);

// Refcounted handle store (v1 SetHandle, puppet_stim.cpp:55-61): +4 is the soft count; the last release of a dead
// container goes back to the pool at 0x04DD5FA0.
void SetHandle(char* ev, int off, char* h) {
    InterlockedIncrement((volatile LONG*)(h + 4));
    char* old = (char*)(uintptr_t)InterlockedExchange((volatile LONG*)(ev + off), (LONG)(uintptr_t)h);
    if (old && !InterlockedDecrement((volatile LONG*)(old + 4)) && (*(const uint32_t*)(old + 8) & 0xFFFFFF) == 0)
        ((Release_t)0x00A094D0)((void*)0x04DD5FA0, old);
}

// The entity's own handle (entity +0xC8), only when it decodes back to the entity (h[0] & (h[2] >> 31)).
char* OwnHandle(void* ent) {
    uint32_t h = 0;
    if (!ent || !mem::Read((uintptr_t)ent + 0xC8, &h) || !h) return nullptr;
    return mem::HandleObject((const void*)(uintptr_t)h) == ent ? (char*)(uintptr_t)h : nullptr;
}

bool Pos(const void* e, float* p) { return mem::Read(&((const Entity*)e)->m_GlobalMatrix.M41, p, 12); }

}  // namespace

bool PostStimAs(void* source, void* receiver, int id, bool sourceInBoth, int flags = -1) {
    char* hs = OwnHandle(source);
    char* hr = OwnHandle(receiver);
    if (!hs || !hr) return false;
    char* ev = (char*)((NewEvent_t)0x00FA3260)();
    if (!ev) return false;
    *(uint32_t*)(ev + 0x10) = (uint32_t)id;
    if (flags >= 0) {   // as sub_1340E60 copies a template's: bit 0x200 of u16 +0x14, then bit 7 of its low byte (IDA)
        uint16_t& f = *(uint16_t*)(ev + 0x14);
        f = (uint16_t)((f & ~0x0280u) | ((unsigned)flags & 0x0280u));
    }
    SetHandle(ev, 0x0C, sourceInBoth ? hs : hr);
    SetHandle(ev, 0x08, hs);
    ((Post_t)0x0064A020)(ev, receiver);
    return true;
}

bool PostStim(void* source, void* receiver, int id) { return PostStimAs(source, receiver, id, false); }

int Broadcast(void* source, int id, int maxReceivers, bool sourceInBoth, int flags) {
    char* hs = OwnHandle(source);
    uint32_t mgr = 0;
    if (!hs || !mem::Read(0x04DE6D4Cu, &mgr) || !mgr || id < 0 || id > 1023) return 0;
    // The stimulus table entry for this id (mgr+500)[id]: radius +40, up +52, down +56; the manager defaults otherwise.
    uint32_t table = 0, entry = 0;
    mem::Read(mgr + 500, &table);
    if (table) mem::Read(table + 4u * (uint32_t)id, &entry);
    float r = 0, up = 0, dn = 0;
    if (entry) { mem::Read(entry + 40, &r); mem::Read(entry + 52, &up); mem::Read(entry + 56, &dn); }
    else { mem::Read(mgr + 60, &r); mem::Read(mgr + 72, &up); mem::Read(mgr + 76, &dn); }
    float ps[3];
    if (!Pos(source, ps)) return 0;
    uint32_t arr = 0; uint16_t cnt = 0;
    if (!mem::Read(mgr + 464, &arr) || !mem::Read(mgr + 470, &cnt) || !arr) return 0;
    int got = 0;
    for (unsigned i = 0; i < cnt && got < maxReceivers; ++i) {
        uint32_t el = 0, e = 0, w9c = 0;
        if (!mem::Read(arr + 4u * i, &el) || !el || !mem::Read(el + 112, &e) || !e || e == (uint32_t)(uintptr_t)source) continue;
        if (!mem::Read(e + 156, &w9c) || (w9c & 7) == 1) continue;   // kind 1 bodies are skipped (v1)
        float pe[3];
        if (!Pos((void*)(uintptr_t)e, pe)) continue;
        const float dx = pe[0] - ps[0], dy = pe[1] - ps[1], dz = pe[2] - ps[2];
        if (fabsf(dz) > (dz > 0 ? up : dn) || dx * dx + dy * dy + dz * dz > r * r) continue;
        if (PostStimAs(source, (void*)(uintptr_t)e, id, sourceInBoth, flags)) ++got;
    }
    return got;
}

// ---- guard sight ---------------------------------------------------------------------------------------------------
namespace {
SightChooser g_choose = nullptr;
DetectObserver g_detect = nullptr;
RetargetObserver g_retarget = nullptr;
void* __cdecl Choose(void* obs, void* player, int mode, void* los) {
    void* r = g_choose ? g_choose(obs, player, mode, los) : player;
    if (mode == 2 && g_detect) g_detect(obs, r, los);
    else if (mode == 1 && g_retarget) g_retarget(obs, r, los);
    return r;
}

// 0x0103D61D: ecx = World*, observer [edi+78h] (IDA 2026-11-29: mov eax,[edi+78h]; mov ecx,[eax+5Ch]; push ebx; call).
// [esp+4] belongs to the caller (its pushed ebx): not touched. v1 guard_sight.cpp StubCreate.
__declspec(naked) void StubCreate() {
    __asm {
        mov  eax, 0x0070E810
        call eax
        push 0
        push 0
        push eax
        push dword ptr [edi + 78h]
        call Choose
        add  esp, 16
        ret
    }
}
__declspec(naked) void StubRetarget() {   // 0x0103D7A1: observer [esi+78h], esi = CSLineOfSight
    __asm {
        mov  eax, 0x0070E810
        call eax
        push esi
        push 1
        push eax
        push dword ptr [esi + 78h]
        call Choose
        add  esp, 16
        ret
    }
}
__declspec(naked) void StubDetect() {     // 0x0131EFD5: observer in edx, esi = CRLDetect
    __asm {
        push edx
        mov  eax, 0x0070E810
        call eax
        pop  edx
        push esi
        push 2
        push eax
        push edx
        call Choose
        add  esp, 16
        ret
    }
}
}  // namespace

bool EntityPos(const void* ent, float out[3]) { return ent && Pos(ent, out); }
uint32_t EntityWorld(const void* ent) { return ent ? mem::ReadOr<uint32_t>((uintptr_t)ent + 0x5C, 0) : 0; }   // v1 World(e)
void* DetectTarget(const void* los) {
    uint32_t h = 0;
    return los && mem::Read((uintptr_t)los + 0x74, &h) && h ? mem::HandleObject((const void*)(uintptr_t)h) : nullptr;
}

void SetDetectObserver(DetectObserver f) { g_detect = f; }
void SetRetargetObserver(RetargetObserver f) { g_retarget = f; }
uint32_t SightFlags(const void* los) {
    uint32_t req = 0, f = 0;
    if (!los || !mem::Read((uintptr_t)los + 0xF8, &req) || !req || !mem::Read((uintptr_t)req + 0x10, &f)) return 0;
    return f;
}

bool InstallSight(SightChooser chooser) {
    static int s_done = -1;
    if (chooser) g_choose = chooser;
    if (s_done >= 0) return s_done == 1;
    uintptr_t orig = 0;
    // All three or none: v1 checked every site before patching any (guard_sight.cpp:398-411).
    const bool ok = hooks::CallRedirect("sight", "CreateGetPlayer", 0x0103D61D, (void*)&StubCreate, &orig) &&
                    hooks::CallRedirect("sight", "RetargetGetPlayer", 0x0103D7A1, (void*)&StubRetarget, &orig) &&
                    hooks::CallRedirect("sight", "DetectGetPlayer", 0x0131EFD5, (void*)&StubDetect, &orig);
    s_done = ok ? 1 : 0;
    return ok;
}

}  // namespace v2::engine::stim

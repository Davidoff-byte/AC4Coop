// engine/faction (faction.h).
#include "faction.h"
#include "npc.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <windows.h>
#include <atomic>

namespace v2::engine::faction {
namespace {

using ResolveFn = uint32_t(__cdecl*)(void*);
using LogicFn   = uint32_t(__cdecl*)(void*, char);
using EnemyFn   = int(__cdecl*)(void*, void*);
using ReleaseFn = int(__thiscall*)(void*, void*);

uint32_t Obj(uint32_t cell) { return cell ? (uint32_t)(uintptr_t)mem::HandleObject((const void*)(uintptr_t)cell) : 0; }

// The engine's refcounted handle store (engine/stim SetHandle; v1 puppet_stim.cpp:55-61).
void SetHandle(uint32_t field, uint32_t cell) {
    InterlockedIncrement((volatile LONG*)(uintptr_t)(cell + 4));
    const uint32_t old = (uint32_t)InterlockedExchange((volatile LONG*)(uintptr_t)field, (LONG)cell);
    if (old && !InterlockedDecrement((volatile LONG*)(uintptr_t)(old + 4)) && (mem::ReadOr<uint32_t>(old + 8, 1) & 0xFFFFFF) == 0)
        ((ReleaseFn)0x00A094D0u)((void*)0x04DD5FA0u, (void*)(uintptr_t)old);
}

}  // namespace

bool Read(void* ent, Info* o) {
    *o = Info{};
    if (!ent || !npc::Alive(ent)) return false;
    o->faction = ((ResolveFn)0x0133A4C0u)(ent);
    o->factionVt = o->faction ? mem::ReadOr<uint32_t>(o->faction, 0) : 0;
    const uint32_t c = mem::ReadOr<uint32_t>((uintptr_t)ent + 0xE8, 0);
    o->ai = c ? mem::ReadOr<uint32_t>(c + 0x1C, 0) : 0;
    o->aiFac = o->ai ? mem::ReadOr<uint32_t>(o->ai + 0xA4, 0) : 0;
    o->logic1 = ((LogicFn)0x011D9220u)(ent, 0);
    o->cell1 = o->logic1 ? mem::ReadOr<uint32_t>(o->logic1 + 0x150, 0) : 0;
    o->logic2 = ((LogicFn)0x011D9380u)(ent, 0);
    o->cell2 = o->logic2 ? mem::ReadOr<uint32_t>(o->logic2 + 0x138, 0) : 0;
    o->path = !o->faction ? '0' : (o->ai && o->faction == o->aiFac) ? 'a' : (o->faction == Obj(o->cell1)) ? '1'
            : (o->faction == Obj(o->cell2)) ? '2' : '?';
    return true;
}

int EnemyOf(void* a, void* b) {
    if (!a || !b || !npc::Alive(a) || !npc::Alive(b)) return -1;
    return ((EnemyFn)0x017114C0u)(a, b) ? 1 : 0;
}

char Copy(void* dst, void* src) {
    Info d, s;
    if (!Read(dst, &d) || !Read(src, &s) || !s.faction || d.faction == s.faction) return 0;
    if (d.path == 'a' && d.ai) { InterlockedExchange((volatile LONG*)(uintptr_t)(d.ai + 0xA4), (LONG)s.faction); return 'a'; }
    if (d.path == '1' && d.logic1) {
        const uint32_t cell = s.path == '1' ? s.cell1 : s.path == '2' ? s.cell2 : 0;
        if (!cell) return 0;
        SetHandle(d.logic1 + 0x150, cell); return '1';
    }
    if (d.path == '2' && d.logic2) {
        const uint32_t cell = s.path == '2' ? s.cell2 : s.path == '1' ? s.cell1 : 0;
        if (!cell) return 0;
        SetHandle(d.logic2 + 0x138, cell); return '2';
    }
    return 0;
}

// ---- GhostNeutral: EnemyOf answers "no" for a pair with a registered ghost on either side --------------------------------
namespace {
using EnemyOfFn = int(__cdecl*)(void*, void*);
EnemyOfFn g_origEnemyOf = nullptr;
std::atomic<uint32_t> g_ghostEnt[4];
std::atomic<uint32_t> g_neutralOn{0}, s_neutralized{0};
bool IsGhost(void* e) {
    if (!e) return false;
    for (auto& g : g_ghostEnt) if (g.load(std::memory_order_acquire) == (uint32_t)(uintptr_t)e) return true;
    return false;
}
int __cdecl MyEnemyOf(void* a, void* b) {
    if (g_neutralOn.load(std::memory_order_acquire) && (IsGhost(a) || IsGhost(b))) { s_neutralized.fetch_add(1, std::memory_order_relaxed); return 0; }
    return g_origEnemyOf(a, b);
}
}  // namespace

// The fire-at-target signal sub_18FC930 (thiscall int* statechart, int* targetHandleField, 4 args, int* out; retn 18h), called
// only by the GcLShip NavalOrderEvent handler sub_122DF00 case 0 with the order's target field (+0x68): an order aimed at a
// ghost is not dispatched (S-ghostneutral run 2: EnemyOf alone halved the AI's hits on the ghost, 15.6 -> 7.7 per minute)
using FireAtFn = int(__thiscall*)(int*, int*, int, int, int, int, int*);
FireAtFn g_origFireAt = nullptr;
std::atomic<uint32_t> s_fireBlocked{0};
uint32_t CellObject(const int* field) {   // a handle field's object: c[0] & (c[2] >> 31)
    uint32_t c = 0, o = 0; int32_t f = 0;
    if (!field || !mem::Read((uintptr_t)field, &c) || !c || !mem::Read(c, &o) || !mem::Read(c + 8, &f)) return 0;
    return f < 0 ? o : 0;
}
int __fastcall MyFireAt(int* sc, void*, int* target, int a, int b, int c, int d, int* out) {
    if (g_neutralOn.load(std::memory_order_acquire) && IsGhost((void*)(uintptr_t)CellObject(target))) {
        s_fireBlocked.fetch_add(1, std::memory_order_relaxed);
        return 3;   // the dispatcher's own "nothing handled" result (sub_18FC930 returns 3 when no receiver takes it)
    }
    return g_origFireAt(sc, target, a, b, c, d, out);
}

bool InstallNeutral() {
    static const uint8_t kPro[6] = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08 };   // push ebp; mov ebp,esp; mov eax,[ebp+8]
    static const uint8_t kFire[9] = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08, 0x83, 0xE4, 0xF0 };   // 0x018FC930, re-read 2026-12-01
    const bool a = hooks::FunctionHook("faction", "EnemyOf 17114C0 (ghost neutral)", 0x017114C0, kPro, sizeof(kPro), (void*)&MyEnemyOf, (void**)&g_origEnemyOf);
    const bool b = hooks::FunctionHook("faction", "fire-at-target 18FC930 (ghost neutral)", 0x018FC930, kFire, sizeof(kFire), (void*)&MyFireAt, (void**)&g_origFireAt);
    return a && b;
}
uint32_t FireBlocked() { return s_fireBlocked.load(std::memory_order_acquire); }
void SetGhostEnt(int slot, void* ent) { if (slot >= 0 && slot < 4) g_ghostEnt[slot].store((uint32_t)(uintptr_t)ent, std::memory_order_release); }
void SetNeutral(bool on) { g_neutralOn.store(on ? 1u : 0u, std::memory_order_release); }
uint32_t Neutralized() { return s_neutralized.load(std::memory_order_acquire); }

bool SetPlayerShipFlag(void* gcl, void* ent) {
    if (!gcl || !ent || !npc::Alive(ent) || !mem::Readable(gcl, 0x39C) || mem::ReadOr<uint32_t>((uintptr_t)gcl, 0) != 0x026A34E8u ||
        mem::ReadOr<uint32_t>((uintptr_t)gcl + 0xA4, 0) != (uint32_t)(uintptr_t)ent) return false;
    *(volatile uint8_t*)((uintptr_t)gcl + 0x398) = 1;
    return true;
}

}  // namespace v2::engine::faction

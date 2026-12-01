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

// ---- GhostNeutral: the AI ships' target filter refuses a registered ghost -------------------------------------------------
// The AI target picker sub_12323D0 (thiscall GcLShip*, combat manager *(gcl+0x570), settings) keeps its target at GcLShip
// +0x544 (candidates +0x8D8 / +0x8DC) and takes or keeps a ship only when sub_1232260 (thiscall GcLShip*, manager,
// candidate entity, char* out, settings, playerShip; retn 14h) says yes. Its hostility test for any ship but the player's
// is sub_11BBEF0(candidate, self): the faction component's handles (class sub_10A9E80, +128) through sub_19017C0, not
// ResolveFaction / EnemyOf (S-ghostneutral run 3: the game never asked EnemyOf about a ghost). S-ghoststealth run 1's probe:
// every AI ship that hit the ghost held its handle at GcLShip +0x544 / +0x8D8 / +0x8DC (and +0x108 / +0x8E0). Refused here,
// the picker drops a ghost it holds (its LABEL_67 clears +0x544 / +0x8D8 / +0x8DC) and never takes it again.
// sub_1232260's only callers are sub_12323D0's three calls (0x01232636, 0x012326AE, 0x01232717). Raw compares only (any thread).
namespace {
std::atomic<uint32_t> g_ghostEnt[4];
std::atomic<uint32_t> g_neutralOn{0}, s_refused{0};
bool IsGhost(void* e) {
    if (!e) return false;
    for (auto& g : g_ghostEnt) if (g.load(std::memory_order_acquire) == (uint32_t)(uintptr_t)e) return true;
    return false;
}
using TargetOkFn = char(__thiscall*)(void*, void*, void*, char*, void*, void*);
TargetOkFn g_origTargetOk = nullptr;
char __fastcall MyTargetOk(void* gcl, void*, void* mgr, void* cand, char* out, void* settings, void* player) {
    if (g_neutralOn.load(std::memory_order_acquire) && IsGhost(cand)) { s_refused.fetch_add(1, std::memory_order_relaxed); return 0; }
    return g_origTargetOk(gcl, mgr, cand, out, settings, player);
}
}  // namespace

bool InstallNeutral() {
    static const uint8_t kPro[9] = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08, 0x83, 0xE4, 0xF0 };   // 0x01232260, read 2026-12-01
    return hooks::FunctionHook("faction", "AI target filter 1232260 (ghost neutral)", 0x01232260, kPro, sizeof(kPro), (void*)&MyTargetOk, (void**)&g_origTargetOk);
}
void SetGhostEnt(int slot, void* ent) { if (slot >= 0 && slot < 4) g_ghostEnt[slot].store((uint32_t)(uintptr_t)ent, std::memory_order_release); }
void SetNeutral(bool on) { g_neutralOn.store(on ? 1u : 0u, std::memory_order_release); }
uint32_t Refused() { return s_refused.load(std::memory_order_acquire); }

bool SetPlayerShipFlag(void* gcl, void* ent) {
    if (!gcl || !ent || !npc::Alive(ent) || !mem::Readable(gcl, 0x39C) || mem::ReadOr<uint32_t>((uintptr_t)gcl, 0) != 0x026A34E8u ||
        mem::ReadOr<uint32_t>((uintptr_t)gcl + 0xA4, 0) != (uint32_t)(uintptr_t)ent) return false;
    *(volatile uint8_t*)((uintptr_t)gcl + 0x398) = 1;
    return true;
}

}  // namespace v2::engine::faction

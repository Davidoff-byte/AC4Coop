// engine/faction (faction.h).
#include "faction.h"
#include "npc.h"
#include "../core/mem.h"

#include <windows.h>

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

bool SetPlayerShipFlag(void* gcl, void* ent) {
    if (!gcl || !ent || !npc::Alive(ent) || !mem::Readable(gcl, 0x39C) || mem::ReadOr<uint32_t>((uintptr_t)gcl, 0) != 0x026A34E8u ||
        mem::ReadOr<uint32_t>((uintptr_t)gcl + 0xA4, 0) != (uint32_t)(uintptr_t)ent) return false;
    *(volatile uint8_t*)((uintptr_t)gcl + 0x398) = 1;
    return true;
}

}  // namespace v2::engine::faction

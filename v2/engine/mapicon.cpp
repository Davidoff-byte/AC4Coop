// engine/mapicon (mapicon.h).
#include "mapicon.h"
#include "../core/mem.h"

#include <windows.h>

namespace v2::engine::mapicon {
namespace {

uint32_t Mgr() { return mem::ReadOr<uint32_t>(0x04DFB174u, 0); }

void Release(uint32_t* cellVar) {
    using ReleaseFn = int(__thiscall*)(uint32_t*);
    if (*cellVar) ((ReleaseFn)0x016A8F70u)(cellVar);
    *cellVar = 0;
}

}  // namespace

int LegacyMode() {
    const uint32_t m = Mgr();
    return m ? mem::ReadOr<uint8_t>(m + 0xA8, 0) : -1;
}

bool Add(Key* key, void* ent, uint8_t index, uint32_t type) {
    const uint32_t m = Mgr();
    if (!m || !ent || !mem::Readable(ent, 0xCC)) return false;
    const uint32_t cell = mem::ReadOr<uint32_t>((uintptr_t)ent + 0xC8, 0);
    if (!cell || !mem::Readable((void*)(uintptr_t)cell, 12)) return false;
    if (type >= mem::ReadOr<uint16_t>(m + 0x16, 0)) return false;
    InterlockedIncrement((volatile LONG*)(uintptr_t)(cell + 4));   // our key's reference (released by Remove)
    key->cell = cell; key->index = index; key->pad[0] = key->pad[1] = key->pad[2] = 0;
    uint32_t settings = 0;
    using SettingsFn = uint32_t*(__cdecl*)(uint32_t*, uint32_t);
    ((SettingsFn)0x0181A6A0u)(&settings, type);
    if (!settings || settings == 0x04DD5F8Cu) { Release(&settings); Release(&key->cell); return false; }
    using AddFn = int(__cdecl*)(int, Key*, uint32_t, int, int, int, int);
    // sub_18661B0 takes the settings handle by value and releases it itself (0x01866228; its callers add a reference
    // first, sub_F74AB0 0x00F74AD6): the reference sub_181A6A0 gave us (0x0181A757) is handed over, not released again
    // here (review 2026-12-05: two releases per Add freed the manager's type-0x29 settings cell).
    ((AddFn)0x018661B0u)(0, key, settings, 3, 2, 0, -1);   // blink off, known on
    return true;
}

void Remove(Key* key) {
    if (!key->cell) return;
    if (Mgr()) {
        using RemoveFn = int(__cdecl*)(int, Key*);
        ((RemoveFn)0x018600E0u)(0, key);
    }
    Release(&key->cell);
}

}  // namespace v2::engine::mapicon

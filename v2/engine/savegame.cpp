// engine/savegame (savegame.h): two hooks on the game's save layer and the one vector call a read substitution needs.
#include "savegame.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <cstring>

namespace v2::engine::savegame {
namespace mem = v2::mem;
namespace {

using ReadT    = char(__thiscall*)(void* storage, int key, Vec* v);
using WriteT   = char(__thiscall*)(void* storage, int key, const void* src, uint32_t size);
using ReserveT = void*(__thiscall*)(Vec* v, uint32_t newCap, int elemSize, int allocator, int zero);

ReadT    g_origRead = nullptr;
WriteT   g_origWrite = nullptr;
Handlers g_h = {};

char __fastcall MyRead(void* storage, void*, int key, Vec* v) {
    const char r = g_origRead(storage, key, v);
    bool ok = r != 0;
    if (g_h.afterRead) g_h.afterRead(key, ok, v, &ok);
    return ok ? 1 : 0;
}

char __fastcall MyWrite(void* storage, void*, int key, const void* src, uint32_t size) {
    std::vector<uint8_t> subst;
    const bool swap = g_h.beforeWrite && g_h.beforeWrite(key, (const uint8_t*)src, size, subst) && !subst.empty();
    const void* s = swap ? subst.data() : src;
    const uint32_t n = swap ? (uint32_t)subst.size() : size;
    const char r = g_origWrite(storage, key, s, n);
    if (g_h.afterWrite) g_h.afterWrite(key, (const uint8_t*)s, n, r != 0);
    return r;
}

}  // namespace

bool Install(const Handlers& h) {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    g_h = h;
    // 0x005180E0: push ebp; mov ebp,esp; sub esp,234h (9 bytes, position-independent)
    static const uint8_t kWrite[9] = { 0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x34, 0x02, 0x00, 0x00 };
    // 0x005183C0: push ebp; mov ebp,esp; mov eax,4224h (8 bytes; the next instruction is the call to the stack probe)
    static const uint8_t kRead[8] = { 0x55, 0x8B, 0xEC, 0xB8, 0x24, 0x42, 0x00, 0x00 };
    const bool w = hooks::FunctionHook("savegame", "StorageWrite", 0x005180E0, kWrite, sizeof(kWrite), (void*)&MyWrite, (void**)&g_origWrite);
    const bool r = w && hooks::FunctionHook("savegame", "StorageRead", 0x005183C0, kRead, sizeof(kRead), (void*)&MyRead, (void**)&g_origRead);
    s_done = (w && r) ? 1 : 0;
    return s_done == 1;
}

bool Replace(Vec* v, const uint8_t* p, uint32_t n) {
    if (!v || !p || !n || !mem::Readable(v, sizeof(Vec))) return false;
    const uint32_t old = v->size;
    v->size = 0;   // nothing to carry over on a grow (0x00A09BC0 copies size * elemSize)
    ((ReserveT)0x00A09BC0)(v, n, 1, mem::ReadOr<int>(0x04DD5EE0, 0), 0);
    if (!v->ptr || (v->capFlags & 0x1FFFFFFFu) < n) { v->size = old; return false; }   // no grow: the old buffer stands
    memcpy(v->ptr, p, n);
    v->size = n;
    return true;
}

}  // namespace v2::engine::savegame

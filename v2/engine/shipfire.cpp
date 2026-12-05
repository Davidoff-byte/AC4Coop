// engine/shipfire (shipfire.h).
#include "shipfire.h"
#include "ship.h"
#include "npc.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <windows.h>
#include <atomic>

namespace v2::engine::shipfire {
namespace {

using FireFn = int(__thiscall*)(int*, int, int, int, int, int, int*);
FireFn g_orig = nullptr;
std::atomic<uint32_t> g_ownSc{0}, g_ghostSc[4], g_ghostFired[4];
std::atomic<uint32_t> s_calls{0}, s_own{0}, s_ghost{0}, s_dropped{0};

Shot g_ring[16]; int g_head = 0, g_n = 0;
volatile LONG g_lock = 0;
void Lock() { while (InterlockedExchange(&g_lock, 1)) YieldProcessor(); }
void Unlock() { InterlockedExchange(&g_lock, 0); }

uint32_t StatechartOf(void* ent) {   // sub_6F5F70: *(*(ent+0xE8)+0x1C)
    const uint32_t c = ent ? mem::ReadOr<uint32_t>((uintptr_t)ent + 0xE8, 0) : 0;
    return c ? mem::ReadOr<uint32_t>(c + 0x1C, 0) : 0;
}

int __fastcall MyFire(int* scp, void*, int side, int kind, int mode, int force, int flag, int* out) {
    s_calls.fetch_add(1, std::memory_order_relaxed);
    const uint32_t sc = scp ? mem::ReadOr<uint32_t>((uintptr_t)scp, 0) : 0;
    if (sc) {
        if (sc == g_ownSc.load(std::memory_order_acquire)) {
            s_own.fetch_add(1, std::memory_order_relaxed);
            Shot s; s.side = side; s.kind = kind; s.mode = mode; s.force = force; s.flag = flag;
            Lock();
            if (g_n < 16) { g_ring[(g_head + g_n) % 16] = s; ++g_n; } else s_dropped.fetch_add(1, std::memory_order_relaxed);
            Unlock();
        } else {
            for (int k = 0; k < 4; ++k)
                if (g_ghostSc[k].load(std::memory_order_acquire) == sc) { g_ghostFired[k].fetch_add(1, std::memory_order_relaxed); s_ghost.fetch_add(1, std::memory_order_relaxed); break; }
        }
    }
    return g_orig(scp, side, kind, mode, force, flag, out);
}

}  // namespace

bool Install() {
    // push ebx; mov ebx,esp; sub esp,8; and esp,-16 (0x018FC890, re-read 2026-12-01)
    static const uint8_t kPro[9] = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08, 0x83, 0xE4, 0xF0 };
    return hooks::FunctionHook("shipfire", "ship broadside fire signal 18FC890", 0x018FC890, kPro, sizeof(kPro), (void*)&MyFire, (void**)&g_orig);
}

void SetOwn(void* shipEnt) { g_ownSc.store(StatechartOf(shipEnt), std::memory_order_release); }
void SetGhost(int slot, void* shipEnt) { if (slot >= 0 && slot < 4) g_ghostSc[slot].store(StatechartOf(shipEnt), std::memory_order_release); }

bool TakeShot(Shot* out) {
    Lock();
    const bool have = g_n > 0;
    if (have) { *out = g_ring[g_head]; g_head = (g_head + 1) % 16; --g_n; }
    Unlock();
    return have;
}

uint32_t GhostFired(int slot) { return slot >= 0 && slot < 4 ? g_ghostFired[slot].load(std::memory_order_acquire) : 0; }

bool Fire(void* shipEnt, int side, int force) {
    // review 2026-12-05: the ghost may be mid-teardown (far deactivation, engine unspawn): Logic walks its components
    if (!shipEnt || !npc::Alive(shipEnt) || side < 0 || side > 3) return false;
    void* gcl = ship::Logic(shipEnt);
    if (!gcl) return false;
    using OrderFn = void(__cdecl*)(void*, int, char);
    // review 2026-12-05 (S11): orce is a flag byte (sub_11D4A50 stores it at event +0xC3); a wire value is 0 or 1 here
    ((OrderFn)0x011D4A50u)(gcl, side, (char)(force ? 1 : 0));
    return true;
}

Stats GetStats() { return Stats{ s_calls.load(), s_own.load(), s_ghost.load(), s_dropped.load() }; }

}  // namespace v2::engine::shipfire

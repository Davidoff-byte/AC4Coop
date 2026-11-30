// engine/pvp (pvp.h).
#include "pvp.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <windows.h>
#include <atomic>
#include <cstring>

namespace v2::engine::pvp {
namespace {

using HitFn = int(__thiscall*)(void*, void*);
HitFn g_orig = nullptr;
std::atomic<uint32_t> g_ghost[4];
std::atomic<uint32_t> g_self{0};
std::atomic<uint32_t> s_ghostEvents{0}, s_captured{0}, s_dropped{0};

// a small ring of captured hits: written by the event dispatch (any thread), read by the game tick
struct Slot { int slot; Hit h; };
Slot g_ring[16];
int  g_head = 0, g_n = 0;
volatile LONG g_lock = 0;
void Lock() { while (InterlockedExchange(&g_lock, 1)) YieldProcessor(); }
void Unlock() { InterlockedExchange(&g_lock, 0); }

uint32_t Deref(uintptr_t cellField) {   // a handle cell's object: c[0] & (c[2] >> 31)
    uint32_t c = 0, o = 0; int32_t f = 0;
    if (!mem::Read(cellField, &c) || !c || !mem::Read(c, &o) || !mem::Read(c + 8, &f)) return 0;
    return f < 0 ? o : 0;
}

void Vec3(uintptr_t at, float out[3]) { float v[4] = {}; mem::Read((const void*)at, v, sizeof(v)); out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; }

int __fastcall MyHit(void* ctx, void*, uint8_t* evt) {
    const uint32_t ship = ctx ? mem::ReadOr<uint32_t>((uintptr_t)ctx + 0xC, 0) : 0;
    if (ship && evt)
        for (int k = 0; k < 4; ++k) {
            if (g_ghost[k].load(std::memory_order_acquire) != ship) continue;
            s_ghostEvents.fetch_add(1, std::memory_order_relaxed);
            const uint32_t att = Deref((uintptr_t)evt + 0x68);
            if (att && att == g_self.load(std::memory_order_acquire)) {
                Slot s{}; s.slot = k;
                Vec3((uintptr_t)evt + 0x10, s.h.pos); Vec3((uintptr_t)evt + 0x20, s.h.dir); Vec3((uintptr_t)evt + 0x30, s.h.normal);
                s.h.collided = (uint8_t)mem::ReadOr<uint32_t>((uintptr_t)evt + 0x4C, 0);
                s.h.ammo = (uint8_t)mem::ReadOr<uint32_t>((uintptr_t)evt + 0x50, 0);
                s.h.modifier = mem::ReadOr<float>((uintptr_t)evt + 0x54, 1.0f);
                s.h.crewSide = (int8_t)mem::ReadOr<int32_t>((uintptr_t)evt + 0x58, -1);
                s.h.volley = mem::ReadOr<uint32_t>((uintptr_t)evt + 0x5C, 0);
                s.h.flags = (uint8_t)((mem::ReadOr<uint8_t>((uintptr_t)evt + 0x155, 0) ? 1 : 0) | (mem::ReadOr<uint8_t>((uintptr_t)evt + 0x157, 0) ? 2 : 0));
                if (mem::ReadOr<uint8_t>((uintptr_t)evt + 0x154, 0)) {                    // override: +0x40
                    s.h.flags |= 4; s.h.damage = mem::ReadOr<float>((uintptr_t)evt + 0x40, 0.0f);
                } else if (mem::ReadOr<uint8_t>((uintptr_t)evt + 0x156, 0)) {             // own block: base at +0x70+0x48
                    s.h.flags |= 4; s.h.damage = mem::ReadOr<float>((uintptr_t)evt + 0xB8, 0.0f);
                }
                Lock();
                if (g_n < 16) { g_ring[(g_head + g_n) % 16] = s; ++g_n; s_captured.fetch_add(1, std::memory_order_relaxed); }
                else s_dropped.fetch_add(1, std::memory_order_relaxed);
                Unlock();
            }
            return 0;   // the ghost's hull is its owner's: nothing applied here (no damage, no ally message)
        }
    return g_orig(ctx, evt);
}

}  // namespace

bool Install() {
    static const uint8_t kPro[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20 };   // push ebp; mov ebp,esp; sub esp,20h
    return hooks::FunctionHook("pvp", "ship damage event handler 12295A0", 0x012295A0, kPro, sizeof(kPro), (void*)&MyHit, (void**)&g_orig);
}

void SetGhost(int slot, void* gcl) { if (slot >= 0 && slot < 4) g_ghost[slot].store((uint32_t)(uintptr_t)gcl, std::memory_order_release); }
void SetSelf(void* shipEnt) { g_self.store((uint32_t)(uintptr_t)shipEnt, std::memory_order_release); }

bool TakeHit(int* slot, Hit* h) {
    Lock();
    const bool have = g_n > 0;
    if (have) { *slot = g_ring[g_head].slot; *h = g_ring[g_head].h; g_head = (g_head + 1) % 16; --g_n; }
    Unlock();
    return have;
}

Stats GetStats() { return Stats{ s_ghostEvents.load(), s_captured.load(), s_dropped.load() }; }

bool Apply(void* own, void* attacker, const Hit& h) {
    if (!own || !attacker || !mem::Readable(own, 0xD0) || !mem::Readable(attacker, 0xD0)) return false;
    if (!mem::ReadOr<uint32_t>((uintptr_t)own + 0xC8, 0) || !mem::ReadOr<uint32_t>((uintptr_t)attacker + 0xC8, 0)) return false;
    using AllocFn = uint8_t*(__cdecl*)();
    using SetFn = void(__thiscall*)(void*, void*);
    uint8_t* e = ((AllocFn)0x011D0E00u)();
    if (!e) return false;
    ((SetFn)0x0159B1E0u)(e, (uint8_t*)own + 0xC8);        // +0x60 TargetShip
    ((SetFn)0x01CE8600u)(e, (uint8_t*)own + 0xC8);        // +0x64 IntendedTarget
    ((SetFn)0x013242F0u)(e, (uint8_t*)attacker + 0xC8);   // +0x68 DamageSourceEntity
    float v[4] = { h.pos[0], h.pos[1], h.pos[2], 1.0f }; memcpy(e + 0x10, v, 16);
    float d[4] = { h.dir[0], h.dir[1], h.dir[2], 0.0f }; memcpy(e + 0x20, d, 16);
    float n[4] = { h.normal[0], h.normal[1], h.normal[2], 0.0f }; memcpy(e + 0x30, n, 16);
    const uint32_t col = h.collided, ammo = h.ammo; const int32_t side = h.crewSide;
    memcpy(e + 0x4C, &col, 4); memcpy(e + 0x50, &ammo, 4); memcpy(e + 0x54, &h.modifier, 4); memcpy(e + 0x58, &side, 4);
    memcpy(e + 0x5C, &h.volley, 4);
    if (h.flags & 4) { memcpy(e + 0x40, &h.damage, 4); e[0x154] = 1; }
    e[0x155] = (h.flags & 1) ? 1 : 0; e[0x157] = (h.flags & 2) ? 1 : 0;
    ((SetFn)0x0064A020u)(e, own);                         // queued: the owner's handler applies it with its own gates
    return true;
}

float Hull(void* gcl, float* maxHull) {
    float hp = -1.0f, mx = -1.0f;
    if (!gcl || !mem::Read((uintptr_t)gcl + 0xD0, &hp) || !mem::Read((uintptr_t)gcl + 0xB4, &mx)) return -1.0f;
    if (maxHull) *maxHull = mx;
    return hp >= 0.0f && hp < 1.0e7f ? hp : -1.0f;
}

void SetHull(void* gcl, float hp) {
    if (!gcl || !mem::Readable((void*)((uintptr_t)gcl + 0x520), 4) || mem::ReadOr<uint32_t>((uintptr_t)gcl, 0) != 0x026A34E8u) return;
    *(volatile float*)((uintptr_t)gcl + 0xD0) = hp;
    *(volatile float*)((uintptr_t)gcl + 0x520) = hp;
}

}  // namespace v2::engine::pvp

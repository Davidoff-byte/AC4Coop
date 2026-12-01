// engine/fort (fort.h).
#include "fort.h"
#include "npc.h"
#include "../core/hooks.h"
#include "../core/mem.h"
#include "scimitar/World.h"
#include "scimitar/Entity.h"

#include <windows.h>
#include <atomic>
#include <cstring>

namespace v2::engine::fort {
namespace {

using HandlerFn = int(__thiscall*)(void*, void*);
HandlerFn g_orig = nullptr;
std::atomic<uint32_t> g_self{0};
std::atomic<uint32_t> s_handled{0}, s_captured{0}, s_dropped{0};

TowerHit g_ring[16]; int g_head = 0, g_n = 0;
uint32_t g_known[16]; int g_knownHead = 0;   // towers the handler saw (pointers; checked again before any use)
volatile LONG g_lock = 0;
void Lock() { while (InterlockedExchange(&g_lock, 1)) YieldProcessor(); }
void Unlock() { InterlockedExchange(&g_lock, 0); }

uint32_t Deref(uintptr_t cellField) {   // a handle cell's object: c[0] & (c[2] >> 31)
    uint32_t c = 0, o = 0; int32_t f = 0;
    if (!mem::Read(cellField, &c) || !c || !mem::Read(c, &o) || !mem::Read(c + 8, &f)) return 0;
    return f < 0 ? o : 0;
}

bool EntPos(uint32_t ent, float out[3]) { return ent && mem::Read(&((const Entity*)(uintptr_t)ent)->m_GlobalMatrix.M41, out, 12); }
void Vec3(uintptr_t at, float out[3]) { float v[4] = {}; mem::Read((const void*)at, v, sizeof(v)); out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; }

int __fastcall MyTower(void* ctx, void*, uint8_t* ev) {
    s_handled.fetch_add(1, std::memory_order_relaxed);
    const uint32_t tower = ctx ? mem::ReadOr<uint32_t>((uintptr_t)ctx + 0xC, 0) : 0;
    const uint32_t towerEnt = tower ? mem::ReadOr<uint32_t>(tower + 0x174, 0) : 0;
    if (tower && towerEnt && ev && Deref((uintptr_t)ev + 0x38) == towerEnt) {
        Lock();
        bool seen = false;
        for (uint32_t k : g_known) if (k == tower) { seen = true; break; }
        if (!seen) { g_known[g_knownHead] = tower; g_knownHead = (g_knownHead + 1) % 16; }
        Unlock();
        const uint32_t self = g_self.load(std::memory_order_acquire);
        if (self && mem::ReadOr<uint32_t>((uintptr_t)ev + 0x40, 0) == 3 && Deref((uintptr_t)ev + 0x34) == self) {
            TowerHit h{};
            EntPos(towerEnt, h.towerPos);
            Vec3((uintptr_t)ev + 0x10, h.pos); Vec3((uintptr_t)ev + 0x20, h.dir);
            h.damage = mem::ReadOr<float>((uintptr_t)ev + 0x4C, 0.0f);
            h.ammo = mem::ReadOr<uint32_t>((uintptr_t)ev + 0x54, 0);
            h.volley = mem::ReadOr<uint32_t>((uintptr_t)ev + 0x44, 0);
            h.flag = mem::ReadOr<uint8_t>((uintptr_t)ev + 0x58, 0);
            Lock();
            if (g_n < 16) { g_ring[(g_head + g_n) % 16] = h; ++g_n; s_captured.fetch_add(1, std::memory_order_relaxed); }
            else s_dropped.fetch_add(1, std::memory_order_relaxed);
            Unlock();
        }
    }
    return g_orig(ctx, ev);
}

bool IsTowerOf(uint32_t ent, uint32_t* towerOut) {
    using LookupFn = uint32_t(__cdecl*)(uint32_t, char);
    const uint32_t t = ((LookupFn)0x01092CD0u)(ent, 0);   // walks the entity's logic (temp array): game tick only
    if (!t || mem::ReadOr<uint32_t>(t + 0x174, 0) != ent) return false;
    *towerOut = t;
    return true;
}

// the tower entity at p: our last answer if it still is one, else a scan of the world's entities within 4 m
uint32_t g_lastEnt = 0; float g_lastPos[3] = {};
uint32_t FindTowerEnt(const float p[3]) {
    float q[3];
    auto near4 = [&](const float a[3]) { const float dx = a[0] - p[0], dy = a[1] - p[1], dz = a[2] - p[2]; return dx * dx + dy * dy + dz * dz <= 16.0f; };
    uint32_t t = 0;
    if (g_lastEnt && near4(g_lastPos) && EntPos(g_lastEnt, q) && near4(q) && IsTowerOf(g_lastEnt, &t)) return g_lastEnt;
    World* world = World::GetCurrentWorld();
    if (!world) return 0;
    BigArrayData list;
    if (!mem::Read(&world->m_EntityManager.m_Entities, &list, sizeof(list)) || !list.m_ArrayData || list.m_Size <= 0) return 0;
    const int nobj = list.m_Size > 20000 ? 20000 : list.m_Size;
    for (int i = 0; i < nobj; ++i) {
        uint32_t hc = 0, e = 0;
        if (!mem::Read((uintptr_t)list.m_ArrayData + 4u * i, &hc) || !hc || !mem::Read(hc, &e) || !e || !EntPos(e, q) || !near4(q)) continue;
        if (IsTowerOf(e, &t)) { g_lastEnt = e; memcpy(g_lastPos, p, sizeof(g_lastPos)); return e; }
    }
    return 0;
}

}  // namespace

bool Install() {
    static const uint8_t kPro[6] = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08 };   // push ebx; mov ebx,esp; sub esp,8
    return hooks::FunctionHook("fort", "tower NavalFortEvent handler 17FA3D0", 0x017FA3D0, kPro, sizeof(kPro), (void*)&MyTower, (void**)&g_orig);
}

void SetSelf(void* shipEnt) { g_self.store((uint32_t)(uintptr_t)shipEnt, std::memory_order_release); }

bool TakeHit(TowerHit* h) {
    Lock();
    const bool have = g_n > 0;
    if (have) { *h = g_ring[g_head]; g_head = (g_head + 1) % 16; --g_n; }
    Unlock();
    return have;
}

Stats GetStats() { return Stats{ s_handled.load(), s_captured.load(), s_dropped.load() }; }

float Health(void* tower, float* maxHealth) {
    const uint32_t t = (uint32_t)(uintptr_t)tower;
    float h = -1.0f;
    if (!t || !mem::Read(t + 0x16C, &h)) return -1.0f;
    if (maxHealth) {
        *maxHealth = -1.0f;
        const uint32_t s = Deref(t + 0x138);   // the settings, through the weak pointer
        if (s) mem::Read(s + 0xCC, maxHealth);
    }
    return h;
}

void* TowerEntity(void* tower) { return (void*)(uintptr_t)mem::ReadOr<uint32_t>((uintptr_t)tower + 0x174, 0); }

int KnownTowers(void** out, int cap) {
    int n = 0;
    Lock();
    for (int k = 0; k < 16 && n < cap; ++k) {
        const uint32_t t = g_known[(g_knownHead + 15 - k) % 16];
        if (t) out[n++] = (void*)(uintptr_t)t;
    }
    Unlock();
    return n;
}

bool Post(void* towerEnt, void* attacker, const TowerHit& h) {
    if (!towerEnt || !attacker || !mem::Readable(towerEnt, 0xD0) || !mem::Readable(attacker, 0xD0) || !npc::Alive(towerEnt) || !npc::Alive(attacker)) return false;
    using AllocFn = uint8_t*(__cdecl*)();
    using SetFn = void(__thiscall*)(void*, void*);
    using BusFn = void*(__cdecl*)();
    uint8_t* ev = ((AllocFn)0x01082950u)();
    if (!ev) return false;
    ((SetFn)0x01250230u)(ev, (uint8_t*)towerEnt + 0xC8);   // +0x38 TowerEntity
    ((SetFn)0x011AFCF0u)(ev, (uint8_t*)attacker + 0xC8);   // +0x34 Attacker
    const uint32_t type = 3;
    memcpy(ev + 0x40, &type, 4);
    const float p[4] = { h.pos[0], h.pos[1], h.pos[2], 1.0f }, d[4] = { h.dir[0], h.dir[1], h.dir[2], 0.0f };
    memcpy(ev + 0x10, p, 16); memcpy(ev + 0x20, d, 16);
    ev[0x58] = h.flag;
    memcpy(ev + 0x54, &h.ammo, 4); memcpy(ev + 0x4C, &h.damage, 4); memcpy(ev + 0x44, &h.volley, 4);
    void* bus = ((BusFn)0x0128C890u)();
    if (!bus) return false;
    ((SetFn)0x00649FE0u)(ev, bus);
    return true;
}

bool Replay(const TowerHit& h, void* attacker, float* health) {
    if (health) *health = -1.0f;
    const uint32_t ent = FindTowerEnt(h.towerPos);
    if (!ent) return false;
    uint32_t t = 0;
    if (health && IsTowerOf(ent, &t)) *health = Health((void*)(uintptr_t)t, nullptr);
    return Post((void*)(uintptr_t)ent, attacker, h);
}

}  // namespace v2::engine::fort

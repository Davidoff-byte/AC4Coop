// engine/fort (fort.h).
#include "fort.h"
#include "npc.h"
#include "pvp.h"
#include "../core/spin.h"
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
std::atomic<uint32_t> s_handled{0}, s_captured{0}, s_dropped{0}, s_ghostHits{0};

TowerHit g_ring[16]; int g_head = 0, g_n = 0;
uint32_t g_known[kKnownTowers]; int g_knownHead = 0;   // towers the handler or the census saw (pointers; checked again before any use)
SpinLock g_lock;
void Lock() { g_lock.Lock(); }
void Unlock() { g_lock.Unlock(); }

uint32_t Deref(uintptr_t cellField) { return (uint32_t)mem::CellObject(cellField); }   // a handle cell's object (mem.h)

bool EntPos(uint32_t ent, float out[3]) { return ent && mem::Read(&((const Entity*)(uintptr_t)ent)->m_GlobalMatrix.M41, out, 12); }
void Vec3(uintptr_t at, float out[3]) { float v[4] = {}; mem::Read((const void*)at, v, sizeof(v)); out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; }

// Our own replayed hits (Post) carry the ghost as their attacker: marked here so the ghost-shot drop lets them through.
// The bus queues (0x00649FE0 -> sub_4545A0 appends under a lock), so a tick's posts (up to 32 replays) are all marked before
// the first is delivered: a 64-slot ring the tick writes (one writer), the oldest overwritten. An entry lives 10 s (a frame
// hitch must not make our own hit stale; the address of a later event may repeat after an undelivered one).
constexpr int kMine = 64; constexpr uint32_t kMineMs = 10000;
std::atomic<uint32_t> g_mine[kMine], g_mineMs[kMine];
uint32_t g_mineHead = 0;   // tick only
void MarkMine(uint32_t ev) {
    const int i = (int)(g_mineHead++ % kMine);
    g_mine[i].store(0, std::memory_order_release);
    g_mineMs[i].store((uint32_t)GetTickCount(), std::memory_order_release);
    g_mine[i].store(ev, std::memory_order_release);
}
bool TakeMine(uint32_t ev) {
    for (int i = 0; i < kMine; ++i) {
        if (g_mine[i].load(std::memory_order_acquire) != ev) continue;
        const bool fresh = (uint32_t)GetTickCount() - g_mineMs[i].load(std::memory_order_acquire) <= kMineMs;
        uint32_t e = ev;
        if (g_mine[i].compare_exchange_strong(e, 0u) && fresh) return true;
    }
    return false;
}

void NoteTower(uint32_t tower) {
    Lock();
    bool seen = false;
    for (uint32_t k : g_known) if (k == tower) { seen = true; break; }
    if (!seen) { g_known[g_knownHead] = tower; g_knownHead = (g_knownHead + 1) % kKnownTowers; }
    Unlock();
}

int __fastcall MyTower(void* ctx, void*, uint8_t* ev) {
    s_handled.fetch_add(1, std::memory_order_relaxed);
    const uint32_t tower = ctx ? mem::ReadOr<uint32_t>((uintptr_t)ctx + 0xC, 0) : 0;
    const uint32_t towerEnt = tower ? mem::ReadOr<uint32_t>(tower + 0x174, 0) : 0;
    if (tower && towerEnt && ev && Deref((uintptr_t)ev + 0x38) == towerEnt) {
        NoteTower(tower);
        // review 2026-12-05 (S3): a ghost's broadside (PeerShipFire, for the look) hitting a tower here would damage it a second
        // time; the partner's copy relays the real hit (kFortHit). The handler's return is no status (sub_17FA3D0: whatever
        // the last branch left in eax), so the dropped event returns 0.
        if (mem::ReadOr<uint32_t>((uintptr_t)ev + 0x40, 0) == 3 && !TakeMine((uint32_t)(uintptr_t)ev) && pvp::IsGhostShooter(Deref((uintptr_t)ev + 0x34))) {
            s_ghostHits.fetch_add(1, std::memory_order_relaxed);
            return 0;
        }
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
    // review 2026-12-05: the cached g_lastEnt outlives a world reload, and the scans meet entities mid-teardown; the logic
    // walk sub_1092CD0 reads the component list, so only a live entity (npc::Alive: its handle decodes to it, +0x60 set)
    if (!ent || !npc::Alive((void*)(uintptr_t)ent)) return false;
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

Stats GetStats() { return Stats{ s_handled.load(), s_captured.load(), s_dropped.load(), s_ghostHits.load() }; }

float Health(void* tower, float* maxHealth, float* minHealth) {
    const uint32_t t = (uint32_t)(uintptr_t)tower;
    float h = -1.0f;
    if (!t || !mem::Read(t + 0x16C, &h)) return -1.0f;
    if (maxHealth || minHealth) {
        if (maxHealth) *maxHealth = -1.0f;
        if (minHealth) *minHealth = -1.0f;
        const uint32_t s = Deref(t + 0x138);   // the settings, through the weak pointer (sub_17FA3D0 0x017FA3ED)
        if (s && maxHealth) mem::Read(s + 0xCC, maxHealth);   // the clamp's top (sub_17FA3D0 0x017FA60F)
        if (s && minHealth) mem::Read(s + 0xD0, minHealth);   // its floor: type 4 deals health - min (0x017FA46A)
    }
    return h;
}

bool Disabled(void* tower) { return tower && mem::ReadOr<uint8_t>((uintptr_t)tower + 0x2E3, 0) != 0; }

void* TowerEntity(void* tower) { return (void*)(uintptr_t)mem::ReadOr<uint32_t>((uintptr_t)tower + 0x174, 0); }

int KnownTowers(void** out, int cap) {
    int n = 0;
    Lock();
    for (int k = 0; k < kKnownTowers && n < cap; ++k) {
        const uint32_t t = g_known[(g_knownHead + kKnownTowers - 1 - k) % kKnownTowers];
        if (t) out[n++] = (void*)(uintptr_t)t;
    }
    Unlock();
    return n;
}

bool Post(void* towerEnt, void* attacker, const TowerHit& h) {
    if (!towerEnt || !mem::Readable(towerEnt, 0xD0) || !npc::Alive(towerEnt)) return false;
    // review 2026-12-05 (S11): a ghost mid-teardown is no attacker; the hit still lands (the attacker-less path below)
    if (attacker && (!mem::Readable(attacker, 0xD0) || !npc::Alive(attacker))) attacker = nullptr;
    using AllocFn = uint8_t*(__cdecl*)();
    using SetFn = void(__thiscall*)(void*, void*);
    using BusFn = void*(__cdecl*)();
    uint8_t* ev = ((AllocFn)0x01082950u)();
    if (!ev) return false;
    ((SetFn)0x01250230u)(ev, (uint8_t*)towerEnt + 0xC8);   // +0x38 TowerEntity
    // +0x34 Attacker. Without one it keeps the ctor's null handle (sub_1359A20 sets +0x30..+0x3C to &dword_4DD5F8C): the
    // handler's attacker-less path still applies the damage and skips the player-ship extras (0x017FA4B1, 0x017FA583)
    if (attacker) ((SetFn)0x011AFCF0u)(ev, (uint8_t*)attacker + 0xC8);
    const uint32_t type = 3;
    memcpy(ev + 0x40, &type, 4);
    const float p[4] = { h.pos[0], h.pos[1], h.pos[2], 1.0f }, d[4] = { h.dir[0], h.dir[1], h.dir[2], 0.0f };
    memcpy(ev + 0x10, p, 16); memcpy(ev + 0x20, d, 16);
    ev[0x58] = h.flag;
    memcpy(ev + 0x54, &h.ammo, 4); memcpy(ev + 0x4C, &h.damage, 4); memcpy(ev + 0x44, &h.volley, 4);
    void* bus = ((BusFn)0x0128C890u)();
    if (!bus) return false;
    if (attacker) MarkMine((uint32_t)(uintptr_t)ev);   // before the post: the bus may deliver at once
    ((SetFn)0x00649FE0u)(ev, bus);
    return true;
}

bool PostKill(void* towerEnt) {
    if (!towerEnt || !mem::Readable(towerEnt, 0xD0) || !npc::Alive(towerEnt)) return false;
    using AllocFn = uint8_t*(__cdecl*)();
    using SetFn = void(__thiscall*)(void*, void*);
    using BusFn = void*(__cdecl*)();
    uint8_t* ev = ((AllocFn)0x01082950u)();
    if (!ev) return false;
    ((SetFn)0x01250230u)(ev, (uint8_t*)towerEnt + 0xC8);   // +0x38 TowerEntity (as Post)
    const uint32_t type = 4;
    memcpy(ev + 0x40, &type, 4);
    void* bus = ((BusFn)0x0128C890u)();
    if (!bus) return false;
    ((SetFn)0x00649FE0u)(ev, bus);
    return true;
}

bool Down(void* tower) {
    if (!tower) return false;
    float mx = -1.0f, mn = -1.0f;
    const float h = Health(tower, &mx, &mn);
    if (h < -0.5f) return false;
    return Disabled(tower) || h <= (mn > 0.0f ? mn : 0.0f) + 0.01f;
}

void* TowerAt(const float pos[3]) {
    const uint32_t ent = FindTowerEnt(pos);
    uint32_t t = 0;
    return ent && IsTowerOf(ent, &t) ? (void*)(uintptr_t)t : nullptr;
}

bool Replay(const TowerHit& h, void* attacker, float* health) {
    if (health) *health = -1.0f;
    const uint32_t ent = FindTowerEnt(h.towerPos);
    if (!ent) return false;
    uint32_t t = 0;
    if (health && IsTowerOf(ent, &t)) *health = Health((void*)(uintptr_t)t, nullptr);
    return Post((void*)(uintptr_t)ent, attacker, h);
}

namespace {
bool ReadManager(uint32_t mgr, uint32_t ent, FortInfo* out) {
    FortInfo x{};
    x.mgr = (void*)(uintptr_t)mgr; x.ent = (void*)(uintptr_t)ent;
    if (!EntPos(ent, x.pos) || !mem::Read(mgr + 0x0C, &x.range) || !mem::Read(mgr + 0x32, &x.towers)) return false;
    x.inRange = mem::ReadOr<uint8_t>(mgr + 0x81, 0); x.destroyed = mem::ReadOr<uint8_t>(mgr + 0x83, 0);
    x.target = mem::ReadOr<uint32_t>(mgr + 0x60, 0xFFFFFFFFu); x.hits = mem::ReadOr<uint32_t>(mgr + 0x3C, 0);
    x.acc = mem::ReadOr<float>(mgr + 0x40, 0.0f);
    *out = x;
    return true;
}
}  // namespace

int Census(const float c[3], float radius, FortInfo* out, int cap, int* towers) {
    using NavalFn = uint32_t(__cdecl*)(uint32_t, char);       // sub_11D9380 (retn; null entity -> 0, 0x011D938A)
    using CompFn = uint32_t(__thiscall*)(uint32_t, uint32_t);  // GetComponentByType 0x005200C0 (engine/ship.cpp)
    int nf = 0, nt = 0;
    if (towers) *towers = 0;
    uint32_t mgrCi = 0;
    if (!mem::Read(0x02A8BFC4u, &mgrCi) || !mgrCi) return 0;   // FortTowerManager classinfo (sub_1B6FC30)
    World* world = World::GetCurrentWorld();
    if (!world) return 0;
    BigArrayData list;
    if (!mem::Read(&world->m_EntityManager.m_Entities, &list, sizeof(list)) || !list.m_ArrayData || list.m_Size <= 0) return 0;
    Lock(); memset(g_known, 0, sizeof(g_known)); g_knownHead = 0; Unlock();   // the towers there now (a travel unloads them)
    const int nobj = list.m_Size > 20000 ? 20000 : list.m_Size;
    const float r2 = radius * radius;
    for (int i = 0; i < nobj; ++i) {
        uint32_t hc = 0, e = 0; float q[3];
        if (!mem::Read((uintptr_t)list.m_ArrayData + 4u * i, &hc) || !hc || !mem::Read(hc, &e) || !e || !EntPos(e, q)) continue;
        const float dx = q[0] - c[0], dy = q[1] - c[1];
        if (dx * dx + dy * dy > r2) continue;
        uint32_t t = 0;
        if (!npc::Alive((void*)(uintptr_t)e)) continue;   // GetComponentByType scans the component list (+0x60)
        if (IsTowerOf(e, &t)) { NoteTower(t); ++nt; continue; }
        const uint32_t m = ((CompFn)0x005200C0u)(e, mgrCi);
        if (!m || nf >= cap) continue;
        bool dup = false;
        for (int k = 0; k < nf; ++k) if (out[k].mgr == (void*)(uintptr_t)m) { dup = true; break; }
        if (dup || !ReadManager(m, e, &out[nf])) continue;
        if (const uint32_t f = ((NavalFn)0x011D9380u)(e, 0)) { out[nf].naval = (void*)(uintptr_t)f; out[nf].remaining = mem::ReadOr<uint32_t>(f + 0x10C, 0xFFFFFFFFu); }
        out[nf].friendly = Friendly((void*)(uintptr_t)m);
        ++nf;
    }
    if (towers) *towers = nt;
    return nf;
}

// ---- the land capture -----------------------------------------------------------------------------------------------
namespace {
using ExecFn = int(__thiscall*)(void*);
ExecFn g_origExec = nullptr;
ActionRec g_act[16]; int g_actHead = 0, g_actN = 0;

uint32_t ActionManager(void* action, uint32_t* ent) {
    using EntFn = uint32_t(__thiscall*)(void*);
    using CompFn = uint32_t(__thiscall*)(uint32_t, uint32_t);
    const uint32_t vt = mem::Vtable(action);
    uint32_t entFn = 0, ci = 0;
    if (!vt || !mem::Read(vt + 0x4C, &entFn) || !entFn || !mem::Read(0x02A8BFC4u, &ci) || !ci) return 0;
    const uint32_t e = ((EntFn)(uintptr_t)entFn)(action);   // what Execute asks first (0x017F8BFD)
    *ent = e;
    return e ? ((CompFn)0x005200C0u)(e, ci) : 0;
}

int __fastcall MyExecute(void* self, void*) {
    ActionRec r{};
    uint32_t ent = 0;
    const uint32_t mgr = ActionManager(self, &ent);
    r.mgr = (void*)(uintptr_t)mgr;
    if (mgr) {
        EntPos(ent, r.pos);
        r.action = mem::ReadOr<uint32_t>((uintptr_t)self + 0x20, 0xFFFFFFFFu);
        r.ptype = mem::ReadOr<uint32_t>((uintptr_t)self + 0x28, 0xFFFFFFFFu);
        r.pcount = mem::ReadOr<uint16_t>((uintptr_t)self + 0x32, 0);
        r.applyAll = mem::ReadOr<uint8_t>((uintptr_t)self + 0x40, 0);
        r.before = (uint8_t)Friendly(r.mgr);
    }
    const int ret = g_origExec(self);
    if (mgr) {
        r.after = (uint8_t)Friendly(r.mgr);
        Lock();
        if (g_actN < 16) { g_act[(g_actHead + g_actN) % 16] = r; ++g_actN; }
        Unlock();
    }
    return ret;
}
}  // namespace

bool InstallCapture() {
    return hooks::PointerSlot("fort", "ActionFortTowerManager::Execute slot 0x026F7A50", (void**)0x026F7A50u, (void*)&MyExecute,
                              (void**)&g_origExec, 0x017F8BF0u);
}

bool TakeAction(ActionRec* r) {
    Lock();
    const bool have = g_actN > 0;
    if (have) { *r = g_act[g_actHead]; g_actHead = (g_actHead + 1) % 16; --g_actN; }
    Unlock();
    return have;
}

int Friendly(void* mgr) {
    if (!mgr || !mem::Readable(mgr, 0x84)) return -1;
    using FriendlyFn = uint8_t(__thiscall*)(void*);
    return ((FriendlyFn)0x01B84CC0u)(mgr) ? 1 : 0;
}

bool ApplyTargetType(void* mgr, uint32_t type) {
    if (!mgr || !mem::Readable(mgr, 0x84) || mem::Vtable(mgr) != 0x02722048u) return false;   // a FortTowerManager
    using SetFn = void(__thiscall*)(void*, uint32_t, uint32_t, uint32_t, uint32_t);   // {type, array ptr, u16 cap|flags + u16 count}, interrupt
    ((SetFn)0x01B9B3E0u)(mgr, type, 0u, 0u, 1u);
    return mem::ReadOr<uint32_t>((uintptr_t)mgr + 0x60, 0xFFFFFFFFu) == type;
}

void* ManagerAt(const float c[3], float radius, float out[3]) {
    using CompFn = uint32_t(__thiscall*)(uint32_t, uint32_t);
    uint32_t mgrCi = 0;
    if (!mem::Read(0x02A8BFC4u, &mgrCi) || !mgrCi) return nullptr;
    World* world = World::GetCurrentWorld();
    if (!world) return nullptr;
    BigArrayData list;
    if (!mem::Read(&world->m_EntityManager.m_Entities, &list, sizeof(list)) || !list.m_ArrayData || list.m_Size <= 0) return nullptr;
    const int nobj = list.m_Size > 20000 ? 20000 : list.m_Size;
    const float r2 = radius * radius;
    for (int i = 0; i < nobj; ++i) {
        uint32_t hc = 0, e = 0; float q[3];
        if (!mem::Read((uintptr_t)list.m_ArrayData + 4u * i, &hc) || !hc || !mem::Read(hc, &e) || !e || !EntPos(e, q)) continue;
        const float dx = q[0] - c[0], dy = q[1] - c[1];
        if (dx * dx + dy * dy > r2) continue;
        if (!npc::Alive((void*)(uintptr_t)e)) continue;
        if (const uint32_t m = ((CompFn)0x005200C0u)(e, mgrCi)) { if (out) memcpy(out, q, 12); return (void*)(uintptr_t)m; }
    }
    return nullptr;
}

// ---- the map icons -------------------------------------------------------------------------------------------------
namespace {
volatile LONG g_iconScan = 0;            // 0 not started, 1 running, 2 done
uint32_t g_icons[16]; volatile LONG g_iconN = 0;

DWORD WINAPI IconScan(void*) {
    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t a = 0x10000;
    int n = 0;
    static uint8_t buf[0x10000];
    while (a < 0xFFFF0000u && n < 16 && VirtualQuery((void*)a, &mbi, sizeof(mbi))) {
        const uintptr_t base = (uintptr_t)mbi.BaseAddress, size = mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && (mbi.Protect == PAGE_READWRITE || mbi.Protect == PAGE_EXECUTE_READWRITE)) {
            for (uintptr_t off = 0; off < size && n < 16; off += sizeof(buf)) {
                const size_t len = (size - off) < sizeof(buf) ? (size_t)(size - off) : sizeof(buf);
                if (!mem::Read((const void*)(base + off), buf, len)) continue;
                for (size_t i = 0; i + 0x60 <= len && n < 16; i += 4) {
                    uint32_t v, cb, self;
                    memcpy(&v, buf + i, 4);
                    if (v != 0x026C3A88u) continue;
                    memcpy(&cb, buf + i + 0x54, 4); memcpy(&self, buf + i + 0x58, 4);
                    const uint32_t at = (uint32_t)(base + off + i);
                    if (cb == 0x026CB5F8u && self == at) g_icons[n++] = at;
                }
            }
        }
        a = base + size;
        if (!size) break;
    }
    InterlockedExchange(&g_iconN, n);
    InterlockedExchange(&g_iconScan, 2);
    return 0;
}
}  // namespace

void StartIconScan() {
    if (InterlockedCompareExchange(&g_iconScan, 1, 0) != 0) return;
    if (HANDLE h = CreateThread(nullptr, 0, &IconScan, nullptr, 0, nullptr)) CloseHandle(h);
    else InterlockedExchange(&g_iconScan, 0);
}

int Icons(Icon* out, int cap) {
    if (g_iconScan != 2) return 0;
    int k = 0;
    for (int i = 0; i < g_iconN && k < cap; ++i) {
        const uint32_t ic = g_icons[i];
        if (mem::Vtable((void*)(uintptr_t)ic) != 0x026C3A88u) continue;
        Icon x{};
        x.icon = (void*)(uintptr_t)ic;
        if (!mem::Read((const void*)(uintptr_t)(ic + 0x04), x.pos, 12)) continue;
        x.settings = mem::ReadOr<uint32_t>(ic + 0x20, 0); x.flags = mem::ReadOr<uint32_t>(ic + 0x2C, 0);
        x.key = mem::ReadOr<uint32_t>(ic + 0x3C, 0); x.here = mem::ReadOr<uint8_t>(ic + 0x50, 0);
        out[k++] = x;
    }
    return k;
}

}  // namespace v2::engine::fort

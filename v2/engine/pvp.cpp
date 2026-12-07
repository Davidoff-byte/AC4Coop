// engine/pvp (pvp.h).
#include "pvp.h"
#include "npc.h"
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

std::atomic<uint32_t> g_pvpOn{0}, g_selfGcl{0}, g_hostCovers{0}, g_dropGhostShots{0}, s_ghostShots{0};
// naval registries (slot = the sync module's table index): host AI ships by entity, guest bound hulls by GcLShip/entity
std::atomic<uint32_t> g_aiEnt[kSlots], g_aiId[kSlots], g_repGcl[kSlots], g_repEnt[kSlots], g_repId[kSlots];
std::atomic<uint32_t> s_repEvents{0}, s_repOther{0}, s_toHost{0}, s_aiOnGhost{0}, s_ownDropped{0}, s_navDropped{0};
std::atomic<uint32_t> g_lastGhostAtt{0};   // [Dev] TargetProbe
// [Coop] SharedRewards: our own last hit per slot: the ship's netId at the hit and the time (GetTickCount ms | 1; 0 none).
// A netId is never reused in a host session (sync/ships counter), so a record outlives its slot's rebinding safely.
std::atomic<uint32_t> g_aiHitMs[kSlots], g_aiHitId[kSlots], g_repHitMs[kSlots], g_repHitId[kSlots];
NavalHit g_nring[32];
int      g_nhead = 0, g_nn = 0;

void ReadHit(uint8_t* evt, Hit& h) {
    Vec3((uintptr_t)evt + 0x10, h.pos); Vec3((uintptr_t)evt + 0x20, h.dir); Vec3((uintptr_t)evt + 0x30, h.normal);
    h.collided = (uint8_t)mem::ReadOr<uint32_t>((uintptr_t)evt + 0x4C, 0);
    h.ammo = (uint8_t)mem::ReadOr<uint32_t>((uintptr_t)evt + 0x50, 0);
    h.modifier = mem::ReadOr<float>((uintptr_t)evt + 0x54, 1.0f);
    h.crewSide = (int8_t)mem::ReadOr<int32_t>((uintptr_t)evt + 0x58, -1);
    h.volley = mem::ReadOr<uint32_t>((uintptr_t)evt + 0x5C, 0);
    h.flags = (uint8_t)((mem::ReadOr<uint8_t>((uintptr_t)evt + 0x155, 0) ? 1 : 0) | (mem::ReadOr<uint8_t>((uintptr_t)evt + 0x157, 0) ? 2 : 0));
    if (mem::ReadOr<uint8_t>((uintptr_t)evt + 0x154, 0)) {                    // override: +0x40
        h.flags |= 4; h.damage = mem::ReadOr<float>((uintptr_t)evt + 0x40, 0.0f);
    } else if (mem::ReadOr<uint8_t>((uintptr_t)evt + 0x156, 0)) {             // own block: base at +0x70+0x48
        h.flags |= 4; h.damage = mem::ReadOr<float>((uintptr_t)evt + 0xB8, 0.0f);
    }
}

void PushNaval(const NavalHit& n) {
    Lock();
    if (g_nn < 32) { g_nring[(g_nhead + g_nn) % 32] = n; ++g_nn; } else s_navDropped.fetch_add(1, std::memory_order_relaxed);
    Unlock();
}

int Find(std::atomic<uint32_t>* tab, uint32_t v) {
    if (!v) return -1;
    for (int i = 0; i < kSlots; ++i) if (tab[i].load(std::memory_order_acquire) == v) return i;
    return -1;
}

// The events Apply queued: they are the owner's own replay and run as they are (S-naval run 1: the one-authority drop
// below took the relayed AI hits we queued on our own Jackdaw with a bound hull as the attacker: 70 dropped). The pool
// slot of a queued event stays ours until its handler ran, so its address identifies it until that first call.
std::atomic<uint32_t> g_mine[32];
std::atomic<uint32_t> g_mineMs[32];   // GetTickCount when queued: an entry older than 10 s is stale (review 2026-12-05:
std::atomic<uint32_t> g_mineHead{0};  // a queued event discarded before its handler left its pool address marked ours)

bool TakeMine(uint32_t evt) {
    const uint32_t now = GetTickCount();
    for (int i = 0; i < 32; ++i) {
        uint32_t v = evt;
        if (g_mine[i].load(std::memory_order_acquire) == evt && now - g_mineMs[i].load(std::memory_order_acquire) <= 10000 &&
            g_mine[i].compare_exchange_strong(v, 0u)) return true;
    }
    return false;
}

// [Coop] SharedRewards: a hit by our own Jackdaw on a registered ship (before any branch below: our relayed guest hits
// and the events Apply queued count too)
std::atomic<uint32_t> g_noteHits{0};
void NoteLocalHit(uint32_t ship, uint8_t* evt) {
    if (!g_noteHits.load(std::memory_order_acquire)) return;
    const uint32_t self = g_self.load(std::memory_order_acquire);
    if (!self || Deref((uintptr_t)evt + 0x68) != self) return;
    const uint32_t now = (uint32_t)GetTickCount() | 1u;
    if (const int a = Find(g_aiEnt, mem::ReadOr<uint32_t>(ship + 0xA4, 0)); a >= 0) {
        g_aiHitId[a].store(g_aiId[a].load(std::memory_order_acquire), std::memory_order_release); g_aiHitMs[a].store(now, std::memory_order_release);
    }
    if (const int r = Find(g_repGcl, ship); r >= 0) {
        g_repHitId[r].store(g_repId[r].load(std::memory_order_acquire), std::memory_order_release); g_repHitMs[r].store(now, std::memory_order_release);
    }
}

int __fastcall MyHit(void* ctx, void*, uint8_t* evt) {
    const uint32_t ship = ctx ? mem::ReadOr<uint32_t>((uintptr_t)ctx + 0xC, 0) : 0;
    if (!ship || !evt) return g_orig(ctx, evt);
    NoteLocalHit(ship, evt);
    if (TakeMine((uint32_t)(uintptr_t)evt)) return g_orig(ctx, evt);
    for (int k = 0; k < 4; ++k) {
        if (g_ghost[k].load(std::memory_order_acquire) != ship) continue;
        s_ghostEvents.fetch_add(1, std::memory_order_relaxed);
        const uint32_t att = Deref((uintptr_t)evt + 0x68);
        if (att && att != g_self.load(std::memory_order_acquire)) g_lastGhostAtt.store(att, std::memory_order_release);
        if (att && att == g_self.load(std::memory_order_acquire)) {
            if (g_pvpOn.load(std::memory_order_acquire)) {
                Slot s{}; s.slot = k; ReadHit(evt, s.h);
                Lock();
                if (g_n < 16) { g_ring[(g_head + g_n) % 16] = s; ++g_n; s_captured.fetch_add(1, std::memory_order_relaxed); }
                else s_dropped.fetch_add(1, std::memory_order_relaxed);
                Unlock();
            }
        } else if (const int a = Find(g_aiEnt, att); a >= 0) {   // host: our AI ship hit the partner's ghost
            NavalHit n{}; n.kind = 2; n.slot = k; n.netId = g_aiId[a].load(std::memory_order_acquire); ReadHit(evt, n.h);
            if (n.netId) { PushNaval(n); s_aiOnGhost.fetch_add(1, std::memory_order_relaxed); }
        }
        return 0;   // the ghost's hull is its owner's: nothing applied here (no damage, no ally message)
    }
    // [Coop] PeerShipFire: a ghost fires the partner's broadsides here for the look; their real hits are the partner's own
    // copy's (relayed by PvpShips / Naval / Forts), so a hit by a ghost that we did not queue applies nothing here
    if (g_dropGhostShots.load(std::memory_order_acquire)) {
        const uint32_t att = Deref((uintptr_t)evt + 0x68);
        for (int k = 0; att && k < 4; ++k) {
            const uint32_t g = g_ghost[k].load(std::memory_order_acquire);
            if (g && mem::ReadOr<uint32_t>(g + 0xA4, 0) == att) { s_ghostShots.fetch_add(1, std::memory_order_relaxed); return 0; }
        }
    }
    if (const int r = Find(g_repGcl, ship); r >= 0) {   // guest: a bound hull is the host's ship
        s_repEvents.fetch_add(1, std::memory_order_relaxed);
        const uint32_t att = Deref((uintptr_t)evt + 0x68);
        if (att && att == g_self.load(std::memory_order_acquire)) {
            NavalHit n{}; n.kind = 1; n.slot = r; n.netId = g_repId[r].load(std::memory_order_acquire); ReadHit(evt, n.h);
            if (n.netId) { PushNaval(n); s_toHost.fetch_add(1, std::memory_order_relaxed); }
        } else s_repOther.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    if (ship == g_selfGcl.load(std::memory_order_acquire) && g_hostCovers.load(std::memory_order_acquire)) {
        const uint32_t att = Deref((uintptr_t)evt + 0x68);
        if (Find(g_repEnt, att) >= 0) { s_ownDropped.fetch_add(1, std::memory_order_relaxed); return 0; }   // the host's copy decides
    }
    return g_orig(ctx, evt);
}

}  // namespace

bool Install() {
    static const uint8_t kPro[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20 };   // push ebp; mov ebp,esp; sub esp,20h
    return hooks::FunctionHook("pvp", "ship damage event handler 12295A0", 0x012295A0, kPro, sizeof(kPro), (void*)&MyHit, (void**)&g_orig);
}

uint32_t LastGhostAttacker() { return g_lastGhostAtt.load(std::memory_order_acquire); }
void SetGhost(int slot, void* gcl) { if (slot >= 0 && slot < 4) g_ghost[slot].store((uint32_t)(uintptr_t)gcl, std::memory_order_release); }
void SetSelf(void* shipEnt) { g_self.store((uint32_t)(uintptr_t)shipEnt, std::memory_order_release); }
void SetGhostShotDrop(bool on) { g_dropGhostShots.store(on ? 1u : 0u, std::memory_order_release); }
uint32_t GhostShotsDropped() { return s_ghostShots.load(std::memory_order_acquire); }
bool IsGhostShooter(uint32_t ent) {
    if (!ent || !g_dropGhostShots.load(std::memory_order_acquire)) return false;
    for (int k = 0; k < 4; ++k) {
        const uint32_t g = g_ghost[k].load(std::memory_order_acquire);
        if (g && mem::ReadOr<uint32_t>(g + 0xA4, 0) == ent) return true;
    }
    return false;
}

bool TakeHit(int* slot, Hit* h) {
    Lock();
    const bool have = g_n > 0;
    if (have) { *slot = g_ring[g_head].slot; *h = g_ring[g_head].h; g_head = (g_head + 1) % 16; --g_n; }
    Unlock();
    return have;
}

Stats GetStats() { return Stats{ s_ghostEvents.load(), s_captured.load(), s_dropped.load() }; }

bool Apply(void* own, void* attacker, const Hit& h, bool mine) {
    // attacker may be null (S-sea-defaults run 2: the AI ship that hit our ghost on the host had no bound hull here, 4 of
    // 14 test hits lost): the handler then needs +0x156 (0x12295CE: no source and +0x156 clear = no hit); with the
    // override (+0x154) the base stays +0x40, and the attacker-only rules (faction multiplier, cripple) see no attacker
    if (!own || !mem::Readable(own, 0xD0) || !npc::Alive(own)) return false;   // S-sea-defaults run 5: a sunk ship mid-teardown
    if (attacker && (!mem::Readable(attacker, 0xD0) || !npc::Alive(attacker))) attacker = nullptr;
    if (!attacker && !(h.flags & 4)) return false;   // no base without an override when there is no attacker
    using AllocFn = uint8_t*(__cdecl*)();
    using SetFn = void(__thiscall*)(void*, void*);
    uint8_t* e = ((AllocFn)0x011D0E00u)();
    if (!e) return false;
    ((SetFn)0x0159B1E0u)(e, (uint8_t*)own + 0xC8);        // +0x60 TargetShip
    ((SetFn)0x01CE8600u)(e, (uint8_t*)own + 0xC8);        // +0x64 IntendedTarget
    if (attacker) ((SetFn)0x013242F0u)(e, (uint8_t*)attacker + 0xC8);   // +0x68 DamageSourceEntity
    else e[0x156] = 1;                                                 // no source: the event's own data (see above)
    float v[4] = { h.pos[0], h.pos[1], h.pos[2], 1.0f }; memcpy(e + 0x10, v, 16);
    float d[4] = { h.dir[0], h.dir[1], h.dir[2], 0.0f }; memcpy(e + 0x20, d, 16);
    float n[4] = { h.normal[0], h.normal[1], h.normal[2], 0.0f }; memcpy(e + 0x30, n, 16);
    const uint32_t col = h.collided, ammo = h.ammo; const int32_t side = h.crewSide;
    memcpy(e + 0x4C, &col, 4); memcpy(e + 0x50, &ammo, 4); memcpy(e + 0x54, &h.modifier, 4); memcpy(e + 0x58, &side, 4);
    memcpy(e + 0x5C, &h.volley, 4);
    if (h.flags & 4) { memcpy(e + 0x40, &h.damage, 4); e[0x154] = 1; }
    e[0x155] = (h.flags & 1) ? 1 : 0; e[0x157] = (h.flags & 2) ? 1 : 0;
    if (mine) {
        const uint32_t k = g_mineHead.fetch_add(1, std::memory_order_relaxed) % 32;
        g_mineMs[k].store(GetTickCount(), std::memory_order_release);
        g_mine[k].store((uint32_t)(uintptr_t)e, std::memory_order_release);
    }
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

void SetPvp(bool on) { g_pvpOn.store(on ? 1u : 0u, std::memory_order_release); }

bool InstallOnce() {
    static int s_state = 0;   // 0 not tried, 1 on, 2 refused (init only, one thread)
    if (!s_state) s_state = Install() ? 1 : 2;
    return s_state == 1;
}

void SetAi(int slot, void* ent, uint32_t netId) {
    if (slot < 0 || slot >= kSlots) return;
    if (!ent) { g_aiEnt[slot].store(0, std::memory_order_release); g_aiId[slot].store(0, std::memory_order_release); return; }
    g_aiId[slot].store(netId, std::memory_order_release); g_aiEnt[slot].store((uint32_t)(uintptr_t)ent, std::memory_order_release);
}

void SetReplica(int slot, void* gcl, void* ent, uint32_t netId) {
    if (slot < 0 || slot >= kSlots) return;
    if (!gcl || !ent) {
        g_repGcl[slot].store(0, std::memory_order_release); g_repEnt[slot].store(0, std::memory_order_release); g_repId[slot].store(0, std::memory_order_release);
        return;
    }
    g_repId[slot].store(netId, std::memory_order_release); g_repEnt[slot].store((uint32_t)(uintptr_t)ent, std::memory_order_release);
    g_repGcl[slot].store((uint32_t)(uintptr_t)gcl, std::memory_order_release);
}

void SetSelfGcl(void* gcl) { g_selfGcl.store((uint32_t)(uintptr_t)gcl, std::memory_order_release); }

void SetNoteHits(bool on) { g_noteHits.store(on ? 1u : 0u, std::memory_order_release); }

#ifdef AC4COOP_DEVTOOLS
void NoteTestHit(uint32_t netId) {   // S-capture: the guest's synthetic hit counts as its own, as the detour above records a real one
    if (!netId || !g_noteHits.load(std::memory_order_acquire)) return;
    const uint32_t now = (uint32_t)GetTickCount() | 1u;
    for (int r = 0; r < kSlots; ++r)
        if (g_repId[r].load(std::memory_order_acquire) == netId) {
            g_repHitId[r].store(netId, std::memory_order_release); g_repHitMs[r].store(now, std::memory_order_release);
        }
}
#endif

uint32_t LocalHitAgeMs(uint32_t netId) {
    if (!netId) return 0xFFFFFFFFu;
    const uint32_t now = (uint32_t)GetTickCount();
    uint32_t best = 0xFFFFFFFFu;
    for (int i = 0; i < kSlots; ++i) {
        uint32_t t = 0;
        if (g_aiHitId[i].load(std::memory_order_acquire) == netId) t = g_aiHitMs[i].load(std::memory_order_acquire);
        if (t && now - t < best) best = now - t;
        t = 0;
        if (g_repHitId[i].load(std::memory_order_acquire) == netId) t = g_repHitMs[i].load(std::memory_order_acquire);
        if (t && now - t < best) best = now - t;
    }
    return best;
}

uint32_t NetIdOf(void* gcl, void* ent) {
    if (const int a = Find(g_aiEnt, (uint32_t)(uintptr_t)ent); a >= 0) return g_aiId[a].load(std::memory_order_acquire);
    if (const int r = Find(g_repGcl, (uint32_t)(uintptr_t)gcl); r >= 0) return g_repId[r].load(std::memory_order_acquire);
    return 0;
}

uint32_t NewestLocalHit(uint32_t* ageMs) {
    const uint32_t now = (uint32_t)GetTickCount();
    uint32_t best = 0xFFFFFFFFu, id = 0;
    for (int i = 0; i < kSlots; ++i) {
        const uint32_t a = g_aiHitMs[i].load(std::memory_order_acquire), r = g_repHitMs[i].load(std::memory_order_acquire);
        const uint32_t ai = g_aiHitId[i].load(std::memory_order_acquire), ri = g_repHitId[i].load(std::memory_order_acquire);
        if (a && ai && now - a < best) { best = now - a; id = ai; }
        if (r && ri && now - r < best) { best = now - r; id = ri; }
    }
    if (ageMs) *ageMs = best;
    return id;
}

void* ReplicaShip(int slot, void** gcl, uint32_t* netId) {
    if (slot < 0 || slot >= kSlots) return nullptr;
    const uint32_t e = g_repEnt[slot].load(std::memory_order_acquire);
    if (gcl) *gcl = e ? (void*)(uintptr_t)g_repGcl[slot].load(std::memory_order_acquire) : nullptr;
    if (netId) *netId = e ? g_repId[slot].load(std::memory_order_acquire) : 0;
    return (void*)(uintptr_t)e;
}

void* AiEntity(int slot, uint32_t* netId) {
    if (slot < 0 || slot >= kSlots) return nullptr;
    const uint32_t e = g_aiEnt[slot].load(std::memory_order_acquire);
    if (netId) *netId = e ? g_aiId[slot].load(std::memory_order_acquire) : 0;
    return (void*)(uintptr_t)e;
}
void SetHostCovers(bool on) { g_hostCovers.store(on ? 1u : 0u, std::memory_order_release); }

bool TakeNaval(NavalHit* out) {
    Lock();
    const bool have = g_nn > 0;
    if (have) { *out = g_nring[g_nhead]; g_nhead = (g_nhead + 1) % 32; --g_nn; }
    Unlock();
    return have;
}

NavalStats GetNavalStats() {
    return NavalStats{ s_repEvents.load(), s_repOther.load(), s_toHost.load(), s_aiOnGhost.load(), s_ownDropped.load(), s_navDropped.load() };
}

bool Checked(void* gcl, void* ent) {
    return gcl && ent && mem::Readable(gcl, 0x7C4) && mem::ReadOr<uint32_t>((uintptr_t)gcl, 0) == 0x026A34E8u &&
           mem::ReadOr<uint32_t>((uintptr_t)gcl + 0xA4, 0) == (uint32_t)(uintptr_t)ent && npc::Alive(ent);
}

bool SetHullEngine(void* gcl, void* ent, float hp) {
    if (!Checked(gcl, ent)) return false;
    using SetHullFn = void(__thiscall*)(void*, float);
    const uint32_t fn = mem::ReadOr<uint32_t>(0x026A34E8u + 0x12C, 0);   // slot +0x12C: sub_12279B0 (-> sub_1225A10)
    if (fn != 0x012279B0u) return false;
    ((SetHullFn)0x012279B0u)(gcl, hp);
    return true;
}

bool SetMaxHullEngine(void* gcl, void* ent, float mx) {
    if (!Checked(gcl, ent) || !(mx >= 1.0f && mx < 1.0e7f)) return false;
    if (mem::ReadOr<uint32_t>(0x026A34E8u + 0x130, 0) != 0x0121F2F0u) return false;   // slot +0x130 (IDA)
    ((void(__thiscall*)(void*, float))0x0121F2F0u)(gcl, mx);
    return true;
}

bool ShipHull(void* gcl, void* ent, float* hp, float* maxHull, int* crippled) {
    if (!Checked(gcl, ent)) return false;
    float h = -1.0f, m = -1.0f;
    if (!mem::Read((uintptr_t)gcl + 0xD0, &h) || !mem::Read((uintptr_t)gcl + 0xB4, &m) || !(h > -1.0e7f && h < 1.0e7f)) return false;
    if (hp) *hp = h;
    if (maxHull) *maxHull = m;
    if (crippled) *crippled = mem::ReadOr<uint8_t>((uintptr_t)gcl + 0x7C0, 0) ? 1 : 0;
    return true;
}

}  // namespace v2::engine::pvp

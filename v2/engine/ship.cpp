#include "../core/finite.h"
#include "ship.h"
#include "npc.h"
#include "world.h"
#include "../core/crash_ctx.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "scimitar/Entity.h"
#include "scimitar/World.h"
#include "scimitar/AI/Human.h"
#include "scimitar/Components/PhysicComponent.h"

#include <atomic>
#include <windows.h>
#include <intrin.h>
#include <cmath>

namespace v2::engine::ship {
namespace {

constexpr uint32_t kVtShip = 0x01E4A128u, kVtShipPhysic = 0x0272D378u;
constexpr uintptr_t kNavalDesc = 0x028B168Cu;   // holds the naval manager's ClassDescriptor*

void* NavalManager() {
    World* w = (World*)CurrentWorld();
    uint32_t desc = 0;
    if (!w || !mem::Read(kNavalDesc, &desc) || !desc) return nullptr;
    return w->GetWorldComponentByType((ClassDescriptor*)(uintptr_t)desc);
}

void* Resolve(const Handle& h) {   // a handle container's object, or null for the empty container (dev/compat.cpp)
    uint32_t c = 0;
    if (!mem::Read(&h, &c, 4) || !c || c == 0x04DD5F8Cu) return nullptr;
    uint32_t o = 0;
    if (!mem::Read(c, &o) || !o || o == 0x04DD5F8Cu) return nullptr;
    return (void*)(uintptr_t)o;
}

uint32_t PhysicOf(uint32_t e) {   // the ShipPhysicComponent in the entity's component array
    uint16_t n = 0; uint32_t data = 0;
    if (!mem::Read(e + 0x66, &n) || n < 1 || n > 96 || !mem::Read(e + 0x60, &data) || !data) return 0;
    uint32_t comps[96];
    if (!mem::Read((const void*)(uintptr_t)data, comps, n * 4u)) return 0;
    for (int k = 0; k < n; ++k) if (comps[k] && mem::ReadOr<uint32_t>(comps[k], 0) == kVtShipPhysic) return comps[k];
    return 0;
}

}  // namespace

bool IsShip(void* ent) { return ent && mem::Readable(ent, 0xA0) && mem::ReadOr<uint32_t>((uintptr_t)ent, 0) == kVtShip; }

uint8_t ClassOf(void* ent) {
    uint32_t f = 0;
    if (!ent || !mem::Read((uintptr_t)ent + 0x9C, &f)) return 0;
    return ((f & 7u) == 3u && (f & 0x1F8u) == 0xE8u) ? (uint8_t)((f >> 9) & 0x3Fu) : 0;
}

bool Pose(void* ent, float pos[3], float quat[4]) {
    if (!IsShip(ent)) return false;
    HookMath::Transform m;
    if (!mem::Read(&((const Entity*)ent)->m_GlobalMatrix, &m, sizeof(m))) return false;
    pos[0] = m.M41; pos[1] = m.M42; pos[2] = m.M43;
    HookMath::Quaternion q; HookMath::FromMatrix(&m, &q);
    quat[0] = q.x; quat[1] = q.y; quat[2] = q.z; quat[3] = q.w;
    return true;
}

int List(Hull* out, int cap) {
    void* mgr = NavalManager();
    if (!mgr) return 0;
    uint32_t list = 0; uint16_t n = 0;
    if (!mem::Read((uintptr_t)mgr + 0x3E8, &list) || !list || !mem::Read((uintptr_t)mgr + 0x3EE, &n)) return 0;
    int got = 0;
    for (int i = 0; i < (int)n && i < 256 && got < cap; ++i) {
        uint32_t hc = 0; int32_t valid = 0; uint32_t ent = 0;
        if (!mem::Read(list + (uint32_t)i * 0xD0u, &hc) || !hc || !mem::Read(hc + 8, &valid) || valid >= 0 || !mem::Read(hc, &ent)) continue;
        void* e = (void*)(uintptr_t)ent;
        Hull h{};
        h.ent = e; h.cls = ClassOf(e);
        if (!Pose(e, h.pos, h.quat)) continue;
        out[got++] = h;
    }
    return got;
}

namespace {
std::atomic<uintptr_t> g_ghost[8];
// On always (review 2026-12-05): standing on a partner's ghost without WalkPartnerShip made it "our ship" for the stream,
// the broadside capture and the pvp / fort self ids.
std::atomic<int>       g_excludeGhosts{1};
std::atomic<uint32_t>  g_ghostSkips{0};
std::atomic<uintptr_t> g_lastOwn{0};   // the last own Jackdaw PlayerShip answered (exclusion on only)
}  // namespace

void GhostSet(int slot, void* ent) { if (slot >= 0 && slot < 8) g_ghost[slot].store((uintptr_t)ent, std::memory_order_release); }
bool IsGhost(void* ent) {
    if (!ent) return false;
    for (std::atomic<uintptr_t>& g : g_ghost) if (g.load(std::memory_order_acquire) == (uintptr_t)ent) return true;
    return false;
}
void ExcludeGhosts(bool on) { g_excludeGhosts.store(on ? 1 : 0, std::memory_order_release); }
uint32_t GhostExclusions() { return g_ghostSkips.load(std::memory_order_relaxed); }

void* PlayerShip() {
    Human* h = (Human*)LocalPlayerHuman();
    if (!h) return nullptr;
    const bool ex = g_excludeGhosts.load(std::memory_order_acquire) != 0;
    bool onGhost = false;
    void* s = Resolve(h->m_IsOnShipEntity);
    if (ex && IsGhost(s)) { s = nullptr; onGhost = true; g_ghostSkips.fetch_add(1, std::memory_order_relaxed); }
    if (!s) {
        s = Resolve(h->m_Data.m_Vehicle);
        if (ex && IsGhost(s)) { s = nullptr; onGhost = true; g_ghostSkips.fetch_add(1, std::memory_order_relaxed); }
    }
    if (ex) {
        if (IsShip(s)) g_lastOwn.store((uintptr_t)s, std::memory_order_relaxed);
        else if (onGhost) {   // standing on a ghost: our own Jackdaw is still ours (a live ship, not a ghost, the class we sail)
            // only then (review 2026-12-05: ashore the fallback answered the last Jackdaw, not null)
            void* o = (void*)g_lastOwn.load(std::memory_order_relaxed);
            s = (o && npc::Alive(o) && IsShip(o) && !IsGhost(o) && ClassOf(o) == kJackdaw) ? o : nullptr;
        }
    }
    return IsShip(s) ? s : nullptr;
}

bool DriveOff(void* ent, void** comp, bool* saved) {
    if (!IsShip(ent)) return false;
    const uint32_t c = PhysicOf((uint32_t)(uintptr_t)ent);
    if (!c || !mem::Readable((void*)(uintptr_t)c, 0x80)) return false;
    PhysicComponent* p = (PhysicComponent*)(uintptr_t)c;
    *comp = p; *saved = p->m_DriveEntity;
    p->m_DriveEntity = false;
    return true;
}

void DriveRestore(void* ent, void* comp, bool saved) {
    if (!comp || !IsShip(ent) || PhysicOf((uint32_t)(uintptr_t)ent) != (uint32_t)(uintptr_t)comp) return;
    ((PhysicComponent*)comp)->m_DriveEntity = saved;
}

void Drive(void* ent, HookMath::Transform& m, bool physics) {
    if (IsShip(ent) && npc::Alive(ent) && finite::WriteOk("ship::Drive", ent, m)) ((Entity*)ent)->SetGlobalMatrixInternal(&m, physics);   // Alive: crashes 0x00520FFC / 0x0052111C
}

int ComponentPtrs(void* ent, uint32_t* out, int cap) {
    if (!IsShip(ent)) return 0;
    const uint32_t e = (uint32_t)(uintptr_t)ent;
    uint16_t n = 0; uint32_t data = 0;
    if (!mem::Read(e + 0x66, &n) || n < 1 || n > 96 || !mem::Read(e + 0x60, &data) || !data) return 0;
    uint32_t comps[96];
    if (!mem::Read((const void*)(uintptr_t)data, comps, n * 4u)) return 0;
    for (int k = 0; k < n && k < cap; ++k) out[k] = comps[k];
    return n < cap ? n : cap;
}

uint32_t GuidanceObject(void* ent) {
    uint32_t c[96];
    const int n = ComponentPtrs(ent, c, 96);
    for (int k = 0; k < n; ++k)
        if (c[k] && mem::ReadOr<uint32_t>(c[k], 0) == 0x01E4B160u) return mem::ReadOr<uint32_t>(c[k] + 0x30, 0);
    return 0;
}

namespace {
// S-sea-far run 2: a detour on sub_79B920 refused nothing while the removals went on - that path is not it. The queue is
// sub_5BCBE0(client, req) (thiscall, retn 4): req+0x2C = 4, req+0x24 = 3, appended to the client's unspawn list
// (client+0x4C), which the client pass sub_5B2000 -> sub_5BF290 drains into the world remove. Its naval callers
// sub_1982900 / sub_1982940 queue a request when req+0x30 is set and its owner (req+0x0C) vt[0x4C] says so. S-sea-far run 3:
// those two never saw the ghost; the generic client's siblings sub_F7EEE0 / sub_1007690 queue on req+0x30 alone (the same
// "update the request, then unspawn if flagged" shape). The four periodic call sites (return addresses 0x01982932,
// 0x01982970, 0x00F7EF04, 0x010076B2) are refused for a registered ghost; the explicit one, sub_F9D670 (its a3 forces it),
// still tears it down.
using QueueFn = void(__thiscall*)(void*, void*);
QueueFn g_origQueue = nullptr;
std::atomic<uintptr_t> g_keep[4];
std::atomic<uint32_t>  g_keepRefused{0}, g_keepCaller{0}, g_keepNew{0};
void __fastcall MyQueueUnspawn(void* client, void*, void* req) {
    const uint32_t ra = (uint32_t)(uintptr_t)_ReturnAddress();
    if (req && (ra == 0x01982932u || ra == 0x01982970u || ra == 0x00F7EF04u || ra == 0x010076B2u)) {
        uint32_t c = 0, o = 0; int32_t f = 0;
        if (mem::Read((uintptr_t)req + 0x34, &c) && c && mem::Read(c, &o) && mem::Read(c + 8, &f) && f < 0 && o)
            for (std::atomic<uintptr_t>& k : g_keep)
                if (k.load(std::memory_order_acquire) == o) {
                    g_keepCaller.store(ra, std::memory_order_relaxed);
                    g_keepRefused.fetch_add(1, std::memory_order_relaxed); g_keepNew.store(1, std::memory_order_release);
                    return;
                }
    }
    g_origQueue(client, req);
}
}  // namespace
bool InstallKeepFar() {
    static const uint8_t kPro[7] = { 0x55, 0x8B, 0xEC, 0x53, 0x56, 0x8B, 0xF1 };   // push ebp; mov ebp,esp; push ebx; push esi; mov esi,ecx
    return hooks::FunctionHook("ship", "queue unspawn 5BCBE0 (keep far)", 0x005BCBE0, kPro, sizeof(kPro), (void*)&MyQueueUnspawn, (void**)&g_origQueue);
}
void KeepFarSet(int slot, void* ent) { if (slot >= 0 && slot < 4) g_keep[slot].store((uintptr_t)ent, std::memory_order_release); }
bool KeepFarTake(uint32_t* caller, uint32_t* refused) {
    if (!g_keepNew.exchange(0, std::memory_order_acq_rel)) return false;
    *caller = g_keepCaller.load(std::memory_order_relaxed); *refused = g_keepRefused.load(std::memory_order_relaxed);
    return true;
}

#ifdef AC4COOP_DEVTOOLS
namespace {
std::atomic<uintptr_t> g_watch[32];
std::atomic<uint32_t>  g_watchN{0};
typedef void*(__fastcall* Dtor_t)(void* self, void* edx, int flags);
Dtor_t g_origDtor = nullptr;
std::atomic<uintptr_t> g_dtorEnt{0};   // far probe 3: the ghost's destructor callers (host side lost 67 with 1 world remove)
std::atomic<uint32_t>  g_dtorHit{0};
uint32_t g_dtorFrames[10];
void* __fastcall MyShipDtor(void* self, void* edx, int flags) {   // any thread: atomics and a crumb only
    if (self && (uintptr_t)self == g_dtorEnt.load(std::memory_order_acquire) && !g_dtorHit.load(std::memory_order_relaxed)) {
        void* f[10] = {};
        const USHORT n = CaptureStackBackTrace(0, 10, f, nullptr);
        for (int k = 0; k < 10; ++k) g_dtorFrames[k] = k < n ? (uint32_t)(uintptr_t)f[k] : 0u;
        g_dtorHit.store(1, std::memory_order_release);
    }
    for (std::atomic<uintptr_t>& w : g_watch) {
        uintptr_t v = (uintptr_t)self;
        if (w.load(std::memory_order_relaxed) == v && w.compare_exchange_strong(v, 0)) {
            CrashCtx::Crumb("ship dtor", (uint32_t)(uintptr_t)self, (uint32_t)flags, true);
            break;
        }
    }
    return g_origDtor(self, edx, flags);
}
}  // namespace
volatile uint32_t g_lastWatched = 0;
bool InstallDtorProbe() {
    // The recorder also dumps the EntityBuilder binding context (0x04DF1EF8, 0xB0 bytes, [0] = its entity), that entity,
    // and the last replay ship we built: ship vtable 0x01E4A128 vs a human's tells which object the context names.
    CrashCtx::Watch("bind ctx 04DF1EF8", 0x04DF1EF8u, 0xB0, false);
    CrashCtx::Watch("bind ctx entity", 0x04DF1EF8u, 0x110, true);
    CrashCtx::Watch("last replay ship", (uintptr_t)&g_lastWatched, 0x110, true);
    return hooks::PointerSlot("ship", "dtor probe", (void**)0x01E4A128u, (void*)&MyShipDtor, (void**)&g_origDtor, 0x00503480u);
}
void WatchShip(void* ent) { g_watch[g_watchN.fetch_add(1) & 31].store((uintptr_t)ent); g_lastWatched = (uint32_t)(uintptr_t)ent; }
bool Watched(void* ent) {
    if (!ent) return false;
    for (const std::atomic<uintptr_t>& w : g_watch) if (w.load(std::memory_order_relaxed) == (uintptr_t)ent) return true;
    return false;
}

// Removal probe: every world removal goes through 0x005A8AC0 (cdecl(world, ent): pushes both and calls sub_5A8080 on
// *(0x02AC17A0), its only caller; prologue 55 8B EC 8B 45 0C). For the one entity registered here (the partner's
// ghost), the call's return addresses are kept for the tick to log; the call always goes through. Any thread: atomics.
// The detour itself is shared with the release-build removal watch (RemoveWatchHit, below the #ifdef).
namespace {
std::atomic<uintptr_t> g_probeEnt{0};
std::atomic<uint32_t>  g_probeHit{0};
uint32_t g_probeFrames[10];
}  // namespace
void RemoveProbeHit(void* ent) {
    if (ent && (uintptr_t)ent == g_probeEnt.load(std::memory_order_acquire) && !g_probeHit.load(std::memory_order_relaxed)) {
        void* f[10] = {};
        const USHORT n = CaptureStackBackTrace(1, 10, f, nullptr);
        for (int k = 0; k < 10; ++k) g_probeFrames[k] = k < n ? (uint32_t)(uintptr_t)f[k] : 0u;
        g_probeHit.store(1, std::memory_order_release);
    }
}
bool InstallRemoveProbe() { return InstallRemoveHook(); }
void ProbeRemoveOf(void* ent) {
    g_probeHit.store(0, std::memory_order_release); g_probeEnt.store((uintptr_t)ent, std::memory_order_release);
    g_dtorHit.store(0, std::memory_order_release); g_dtorEnt.store((uintptr_t)ent, std::memory_order_release);
}
bool TakeRemoveProbe(uint32_t frames[10]) {
    if (!g_probeHit.load(std::memory_order_acquire)) return false;
    for (int k = 0; k < 10; ++k) frames[k] = g_probeFrames[k];
    g_probeEnt.store(0, std::memory_order_release); g_probeHit.store(0, std::memory_order_release);
    return true;
}
bool TakeDtorProbe(uint32_t frames[10]) {
    if (!g_dtorHit.load(std::memory_order_acquire)) return false;
    for (int k = 0; k < 10; ++k) frames[k] = g_dtorFrames[k];
    g_dtorEnt.store(0, std::memory_order_release); g_dtorHit.store(0, std::memory_order_release);
    return true;
}
#else
bool InstallDtorProbe() { return false; }
void WatchShip(void*) {}
bool Watched(void*) { return false; }
void RemoveProbeHit(void*) {}
bool InstallRemoveProbe() { return false; }
void ProbeRemoveOf(void*) {}
bool TakeRemoveProbe(uint32_t*) { return false; }
bool TakeDtorProbe(uint32_t*) { return false; }
#endif

// [Coop] RemoveOnce: the world-removal watch. Every removal request goes through 0x005A8AC0 -> sub_5A8080, which
// decrements ent+0xD0 (0x005A8097) and queues the removal; AddEntity's sub_5A7F20 increments the same counter
// (0x005A7F39) and queues the add. A fast travel's World sweep sub_562110 queues one for every entity with +0x50 bit 4
// (0x0056217D), our partner's ghost included (R6 attempt 3, host 11004: "ghost world-removed ... from 00562182" at the
// host's own travel; World and WorldGen unchanged, so IsShip and the gen check still passed, ~300 more pose writes went to
// it, and 5 s later our own Remove queued a second removal; no destructor followed, and the next world unload crashed in a
// statechart walk, 0x009F9444). Track() an entity we built; RemoveRequested() says a removal was queued for it since.
// Any thread: atomics only. Slots are cleared by Untrack (and reused); a full table tracks nothing more (Tracked false).
namespace {
constexpr int kWatch = 256;
std::atomic<uintptr_t> g_wEnt[kWatch];
std::atomic<uint8_t>   g_wHit[kWatch];
std::atomic<uint32_t>  g_wHits{0}, g_wFull{0};
using RemoveFn = int(__cdecl*)(void*, void*);
RemoveFn g_origRemove = nullptr;
bool g_removeHooked = false;
std::atomic<bool> g_watchOn{false};   // [Coop] RemoveOnce (the DevTools probe installs the same detour without it)
int __cdecl MyWorldRemove(void* world, void* ent) {
    if (ent) {
        RemoveProbeHit(ent);
        for (int k = 0; k < kWatch; ++k)
            if (g_wEnt[k].load(std::memory_order_relaxed) == (uintptr_t)ent) { g_wHit[k].store(1, std::memory_order_release); g_wHits.fetch_add(1, std::memory_order_relaxed); }
    }
    return g_origRemove(world, ent);
}
int SlotOf(void* ent) {
    for (int k = 0; k < kWatch; ++k) if (g_wEnt[k].load(std::memory_order_acquire) == (uintptr_t)ent) return k;
    return -1;
}
}  // namespace
bool InstallRemoveHook() {
    if (g_removeHooked) return true;
    static const uint8_t kPro[6] = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x0C };
    g_removeHooked = hooks::FunctionHook("ship", "world remove 5A8AC0", 0x005A8AC0, kPro, sizeof(kPro), (void*)&MyWorldRemove, (void**)&g_origRemove);
    return g_removeHooked;
}
// [Coop] ShipSails (docs/v2/re/ship-visuals.md R1, checked in IDA 2026-12-10): the navigation apply step sub_1A64880
// (thiscall, one stack arg st, retn 4; prologue 55 8B EC 56 8B F1 83 BE F0 00 00 00 00) runs every frame for every AI-driven
// ship. It passes st+0x14 (the sail state) to sub_1220B40 -> sub_1220960 (GcLShip nav+0xEC: +0xCC and the sail objects)
// at 0x01A64900..0x01A6490F, then calls SetRequestedState (nav+0xF0 = the ShipPhysicComponent, vtable slot +0x188) with
// st at 0x01A64936, which copies it into +0x300.. (+0x314 = sail). A registered component gets the other copy's sail in
// st+0x14 for that one call (restored after it), so both writers take it.
namespace {
constexpr int kSailSlots = 48;
std::atomic<uint32_t> g_sComp[kSailSlots], g_sSail[kSailSlots];
std::atomic<uint32_t> g_sailApplied{0};
using NavApplyFn = void(__thiscall*)(void*, uint8_t*);
NavApplyFn g_origNav = nullptr;
bool g_navHooked = false;
void __fastcall MyNavApply(void* nav, void*, uint8_t* st) {
    uint32_t comp = 0;
    if (st && mem::Read((uintptr_t)nav + 0xF0, &comp) && comp) {
        for (int k = 0; k < kSailSlots; ++k) {
            if (g_sComp[k].load(std::memory_order_acquire) != comp) continue;
            const uint32_t want = g_sSail[k].load(std::memory_order_relaxed);
            if (want > 3) break;
            uint32_t was = 0; memcpy(&was, st + 0x14, 4);
            memcpy(st + 0x14, &want, 4);
            g_sailApplied.fetch_add(1, std::memory_order_relaxed);
            g_origNav(nav, st);
            memcpy(st + 0x14, &was, 4);
            return;
        }
    }
    g_origNav(nav, st);
}
}  // namespace
bool InstallSailHook() {
    if (g_navHooked) return true;
    static const uint8_t kPro[13] = { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0xF1, 0x83, 0xBE, 0xF0, 0x00, 0x00, 0x00, 0x00 };
    g_navHooked = hooks::FunctionHook("ship", "nav apply 1A64880", 0x01A64880, kPro, sizeof(kPro), (void*)&MyNavApply, (void**)&g_origNav);
    return g_navHooked;
}
uint32_t SetSail(void* ent, uint32_t sail) {
    if (!g_navHooked || !IsShip(ent)) return 0;
    const uint32_t comp = PhysicOf((uint32_t)(uintptr_t)ent);
    if (!comp) return 0;
    int free = -1;
    for (int k = 0; k < kSailSlots; ++k) {
        const uint32_t c = g_sComp[k].load(std::memory_order_acquire);
        if (c == comp) { g_sSail[k].store(sail, std::memory_order_relaxed); return comp; }
        if (!c && free < 0) free = k;
    }
    if (free < 0) return 0;
    g_sSail[free].store(sail, std::memory_order_relaxed);
    g_sComp[free].store(comp, std::memory_order_release);
    return comp;
}
void ClearSail(uint32_t comp) {
    for (int k = 0; k < kSailSlots; ++k)
        if (comp && g_sComp[k].load(std::memory_order_acquire) == comp) g_sComp[k].store(0, std::memory_order_release);
}
void ClearAllSails() { for (auto& c : g_sComp) c.store(0, std::memory_order_release); }
uint32_t SailApplied() { return g_sailApplied.load(std::memory_order_relaxed); }

bool EnableRemoveWatch() { if (!InstallRemoveHook()) return false; g_watchOn.store(true, std::memory_order_release); return true; }
bool RemoveWatchOn() { return g_watchOn.load(std::memory_order_acquire); }
void Track(void* ent) {
    if (!ent || !RemoveWatchOn()) return;
    // Already tracked (a reserved hull bound, a ghost re-taken): keep its slot and its hit flag. Clearing it let a removal
    // the engine had already queued be asked for a second time (RemoveRequested read 0 again).
    if (SlotOf(ent) >= 0) return;
    int k = -1;
    for (int i = 0; i < kWatch; ++i) if (!g_wEnt[i].load(std::memory_order_acquire)) { k = i; break; }
    if (k < 0) { g_wFull.fetch_add(1, std::memory_order_relaxed); return; }
    g_wHit[k].store(0, std::memory_order_release);
    g_wEnt[k].store((uintptr_t)ent, std::memory_order_release);
}
void Untrack(void* ent) {
    if (!ent) return;
    for (int k = 0; k < kWatch; ++k) {
        uintptr_t v = (uintptr_t)ent;
        if (g_wEnt[k].compare_exchange_strong(v, 0)) g_wHit[k].store(0, std::memory_order_release);
    }
}
bool RemoveRequested(void* ent) {
    if (!ent || !RemoveWatchOn()) return false;
    const int k = SlotOf(ent);
    return k >= 0 && g_wHit[k].load(std::memory_order_acquire) != 0;
}
uint32_t RemoveWatchHits() { return g_wHits.load(std::memory_order_relaxed); }
uint32_t RemoveWatchFull() { return g_wFull.load(std::memory_order_relaxed); }

// [Coop] PeerShipHold. Entity +0xC8 = its own HandleContainer record (dtor sub_526D90 drops the weak count there,
// 0x00526F48). Record: +0 object, +4 weak count, +8 flags | strong count (low 24 bits). The engine's strong release is
// `lock xadd [rec+8], -1`; low 24 bits 0 -> sub_A0C160(ecx = 0x04DD5FA0, rec) (0x0040E72D..0x0040E745), which queues the
// destroy; its flush sub_A0B150 un-queues a record whose strong count is back above 0 (entity-lifecycle.md F5).
uintptr_t HoldRef(void* ent) {
    if (!ent) return 0;
    const uintptr_t rec = mem::ReadOr<uintptr_t>((uintptr_t)ent + 0xC8, 0);
    if (!rec || !mem::Readable((const void*)rec, 0x14) || mem::ReadOr<uintptr_t>(rec, 0) != (uintptr_t)ent) return 0;
    const uint32_t f = mem::ReadOr<uint32_t>(rec + 8, 0);
    if ((f & 0xFFFFFFu) == 0 || (f & 0x1000000u)) return 0;   // already at 0 / destroy queued: not revived
    _InterlockedIncrement((volatile long*)(rec + 8));
    return rec;
}
int WorldAdds(void* ent) { return ent ? mem::ReadOr<int>((uintptr_t)ent + 0xD0, -99) : -99; }
bool ReAdd(void* ent) {
    World* w = World::GetCurrentWorld();
    if (!w || !ent) return false;
    w->AddEntity((Entity*)ent);
    return true;
}
uint32_t HeldStrong(uintptr_t rec) { return rec ? (mem::ReadOr<uint32_t>(rec + 8, 0) & 0xFFFFFFu) : 0; }
void ReleaseRef(uintptr_t rec) {
    if (!rec) return;
    const long v = _InterlockedExchangeAdd((volatile long*)(rec + 8), -1) - 1;
    if ((v & 0xFFFFFF) == 0) ((void(__thiscall*)(uintptr_t, uintptr_t))0x00A0C160)(0x04DD5FA0u, rec);
}


void* AboardShip() {
    Human* h = (Human*)LocalPlayerHuman();
    if (!h) return nullptr;
    void* s = Resolve(h->m_IsOnShipEntity);
    if (g_excludeGhosts.load(std::memory_order_acquire) && IsGhost(s)) { g_ghostSkips.fetch_add(1, std::memory_order_relaxed); return nullptr; }
    return IsShip(s) ? s : nullptr;
}

void* OnShipRaw() {
    Human* h = (Human*)LocalPlayerHuman();
    return h ? Resolve(h->m_IsOnShipEntity) : nullptr;
}

bool LocalSupport(Support* s) {
    *s = Support{};
    Human* h = (Human*)LocalPlayerHuman();
    if (!h || !mem::Readable(&h->m_AIActorDataPtr, 4) || !h->m_AIActorDataPtr) return false;
    void* cc = (void*)h->GetCharacterComponent();
    if (!cc || !mem::Readable(cc, 0x5B0) || mem::ReadOr<uint32_t>((uintptr_t)cc, 0) != 0x01E6EE10u) return false;
    s->cc = cc;
    uint32_t c = 0, o = 0; int32_t valid = 0;   // sub_73EDB0: (*(c+8) >> 31) & *c, c = *(cc+0x2C)
    if (!mem::Read((uintptr_t)cc + 0x2C, &c) || !c || !mem::Read(c + 8, &valid) || valid >= 0 || !mem::Read(c, &o) || !o) return true;
    if (!mem::Readable((void*)(uintptr_t)o, 0x28)) return true;
    s->father = (void*)(uintptr_t)o;
    s->fatherVt = mem::ReadOr<uint32_t>(o, 0);
    s->hier = (void*)(uintptr_t)mem::ReadOr<uint32_t>(o + 0x24, 0);
    uint32_t e = mem::ReadOr<uint32_t>(o + 8, 0);   // sub_73EDC0: the father's owner entity
    s->owner = (void*)(uintptr_t)e;
    for (int k = 0; k < 5 && e && mem::Readable((void*)(uintptr_t)e, 0xA0); ++k) {   // sub_51D580 walks +0x58
        s->chain[s->n++] = (void*)(uintptr_t)e;
        e = mem::ReadOr<uint32_t>(e + 0x58, 0);
    }
    return true;
}

bool HierarchyLag(void* father, float* lag) {
    *lag = -1.0f;
    if (!father || !mem::Readable(father, 0x28)) return false;
    const uint32_t hi = mem::ReadOr<uint32_t>((uintptr_t)father + 0x24, 0), e = mem::ReadOr<uint32_t>((uintptr_t)father + 8, 0);
    if (!hi || !e || mem::ReadOr<uint32_t>(e + 8, 1) != 0) return false;   // owner with an entity father: sub_6BC3A0's matrix
    float snap[3], now[3];
    if (!mem::Read((const void*)(uintptr_t)(hi + 0x60), snap, sizeof(snap)) ||
        !mem::Read((const void*)(uintptr_t)(e + 0x10 + 0x30), now, sizeof(now))) return false;
    const float dx = snap[0] - now[0], dy = snap[1] - now[1], dz = snap[2] - now[2];
    *lag = sqrtf(dx * dx + dy * dy + dz * dz);
    return true;
}

bool HierarchyUpdate(void* father) {
    if (!father || !mem::Readable(father, 0x28) || !mem::ReadOr<uint32_t>((uintptr_t)father + 0x24, 0)) return false;
    // review 2026-12-05 (rule R2: no SEH around an engine call; a fault part-way through moved some children and was
    // swallowed): the father's entity must be live, then the call runs bare (a fault is a crash crash_ctx records)
    const uint32_t e = mem::ReadOr<uint32_t>((uintptr_t)father + 8, 0);
    if (!e || !npc::Alive((void*)(uintptr_t)e)) return false;
    using Fn = void(__thiscall*)(void*);
    ((Fn)0x0074F750u)(father);
    return true;
}

void* WheelOf(void* gcl) {
    if (!gcl) return nullptr;
    void* w = Resolve(*(const Handle*)((uintptr_t)gcl + 0x8E4));
    return w && mem::Readable(w, 0x60) ? w : nullptr;
}

void* Logic(void* ent) {
    if (!IsShip(ent)) return nullptr;
    using Fn = void*(__cdecl*)(void*, char);
    void* g = ((Fn)0x01038330u)(ent, 0);
    if (!g || !mem::Readable(g, 0x3B0) || mem::ReadOr<uint32_t>((uintptr_t)g, 0) != 0x026A34E8u) return nullptr;
    if (mem::ReadOr<uint32_t>((uintptr_t)g + 0xA4, 0) != (uint32_t)(uintptr_t)ent) return nullptr;
    return g;
}

void* LogicRaw(void* ent, uint32_t* vt, uint32_t* ownerEnt) {
    *vt = 0; *ownerEnt = 0;
    if (!IsShip(ent)) return nullptr;
    using Fn = void*(__cdecl*)(void*, char);
    void* g = ((Fn)0x01038330u)(ent, 0);
    if (g) { *vt = mem::ReadOr<uint32_t>((uintptr_t)g, 0); *ownerEnt = mem::ReadOr<uint32_t>((uintptr_t)g + 0xA4, 0); }
    return g;
}

bool RequestedRaw(void* ent, Requested* r) {
    if (!IsShip(ent)) return false;
    const uint32_t c = PhysicOf((uint32_t)(uintptr_t)ent);
    return c && mem::Read(c + 0x314, &r->sail) && mem::Read(c + 0x318, &r->steer) && mem::Read(c + 0x320, &r->speed);
}

bool GetRequested(void* ent, Requested* r) {
    if (!RequestedRaw(ent, r)) return false;
    return r->sail <= 3 && r->steer >= -2.0f && r->steer <= 2.0f && r->speed >= -2.0f && r->speed <= 2.0f;
}

int CaptainAtWheel(void* gcl) {
    uint8_t b = 0;
    if (!gcl || !mem::Read((uintptr_t)gcl + 0x39A, &b)) return -1;
    return b;
}

bool WaterAt(void* ent, float x, float y, float* h) {
    if (!IsShip(ent)) return false;
    const uint32_t c = PhysicOf((uint32_t)(uintptr_t)ent);
    if (!c || !mem::Readable((void*)(uintptr_t)c, 0x370) || !mem::ReadOr<uint32_t>(c + 0x360, 0)) return false;
    alignas(16) float p[4] = { x, y, 0.0f, 0.0f };
    using Fn = float(__thiscall*)(void*, const float*);
    const float v = ((Fn)0x01C4FDB0u)((void*)(uintptr_t)c, p);
    if (!(v > -1000.0f && v < 1000.0f)) return false;
    *h = v;
    return true;
}

bool HalfExtent(void* ent, float* hx, float* hy) {
    if (!IsShip(ent)) return false;
    const uint32_t c = PhysicOf((uint32_t)(uintptr_t)ent);
    float v[4];
    if (!c || !mem::Read((const void*)(uintptr_t)(c + 0x170), v, sizeof(v))) return false;
    if (!(v[0] > 0.5f && v[0] < 80.0f && v[1] > 0.5f && v[1] < 80.0f)) return false;
    *hx = v[0]; *hy = v[1];
    return true;
}

bool EntityMatrix(void* ent, HookMath::Transform* m) {
    return ent && mem::Read(&((const Entity*)ent)->m_GlobalMatrix, m, sizeof(*m));
}

void Remove(void* ent) {
    CrashCtx::Crumb("ship::Remove", (uint32_t)(uintptr_t)ent, 0, true);
    if (!IsShip(ent)) return;
    if (RemoveRequested(ent)) { LOGW("[Ship] remove of %p skipped: its removal is already queued (RemoveOnce)\n", ent); return; }
    uint32_t w = 0;
    if (!mem::Read((uintptr_t)ent + 0x5C, &w) || !w || (void*)(uintptr_t)w != CurrentWorld()) return;   // added to this world only
    ((World*)(uintptr_t)w)->RemoveEntity((Entity*)ent);
}

}  // namespace v2::engine::ship

#include "hitfx.h"
#include "../core/clock.h"
#include "../core/hooks.h"
#include "../core/mem.h"
#include "npc.h"

#include <atomic>
#include <cstring>
#include <intrin.h>

namespace v2::engine::hitfx {
namespace {

// The HumanFXPack accessors SpawnBlood (0x0182C0F0), PlayHitFX (0x01812FD0) and SpawnUnarmedBlood (0x0182C6E0) pass.
constexpr uint32_t kHitGetters[] = { 0x017FCBB0u, 0x017B81D0u, 0x017FCBC0u, 0x017FCBD0u, 0x017FCBE0u, 0x017FCBF0u, 0x017FCCA0u,
                                     0x01629570u, 0x017FCC10u, 0x017FCC20u, 0x017FCC30u, 0x017FCC90u };
constexpr uint32_t kGetTarget = 0x017FCBE0u, kGetTargetKill = 0x017FCBC0u;
constexpr uint32_t kFxPosition = 0x466780C0u;   // SetFXConstantValue id SpawnBlood passes with the hit position

// A handle container -> its object (the engine's own `(h[2] >> 31) & h[0]`).
uintptr_t HandleEnt(uintptr_t hc) {
    if (!hc) return 0;
    int32_t w2 = 0; uintptr_t w0 = 0;
    if (!mem::Read(hc + 8, &w2) || w2 >= 0 || !mem::Read(hc, &w0)) return 0;
    return w0;
}

// ---- watch (engine threads, R3) -------------------------------------------------------------------------------------
std::atomic<uintptr_t> g_body[kWatch];
std::atomic<uint32_t>  g_cnt[kWatch][4];
std::atomic<uint32_t>  g_lastGetter{0};
std::atomic<uint32_t>  g_hitTotal{0};

bool IsHitGetter(uint32_t g) { for (uint32_t h : kHitGetters) if (h == g) return true; return false; }

typedef void*(__cdecl* StartFx_t)(void*, void*, void*, uint32_t);
StartFx_t g_origStart = nullptr;
void* __cdecl MyStartFx(void* out, void* src, void* tgt, uint32_t getter) {
    void* r = g_origStart(out, src, tgt, getter);
    const bool hit = IsHitGetter(getter);
    if (hit) g_hitTotal.fetch_add(1, std::memory_order_relaxed);
    for (int i = 0; i < kWatch; ++i) {
        const uintptr_t b = g_body[i].load(std::memory_order_relaxed);
        if (!b) continue;
        if ((uintptr_t)tgt == b) g_cnt[i][hit ? 0 : 2].fetch_add(1, std::memory_order_relaxed);
        if ((uintptr_t)src == b) g_cnt[i][hit ? 1 : 3].fetch_add(1, std::memory_order_relaxed);
        if (hit && ((uintptr_t)tgt == b || (uintptr_t)src == b)) g_lastGetter.store(getter, std::memory_order_relaxed);
    }
    return r;
}

typedef void(__fastcall* Blood_t)(void* scope, void* edx, uint32_t a3, uint32_t a4, uint32_t a5);
Blood_t g_origBlood = nullptr;
constexpr uint32_t kRing = 64;
struct Slot { std::atomic<uint32_t> seq{0}; Blood b; };
Slot g_ring[kRing];
std::atomic<uint32_t> g_head{0};
uint32_t g_tail = 0;   // tick only

void __fastcall MyBlood(void* scope, void* edx, uint32_t a3, uint32_t a4, uint32_t a5) {
    const uintptr_t sc = (uintptr_t)scope;
    const uintptr_t data = mem::ReadOr<uintptr_t>(sc, 0);
    const uintptr_t aad = data ? mem::ReadOr<uintptr_t>(data + 0x108, 0) : 0;
    const uintptr_t local = mem::ReadOr<uintptr_t>(sc + 4, 0);
    const uint32_t i = g_head.fetch_add(1, std::memory_order_relaxed);
    Slot& sl = g_ring[i % kRing];
    Blood& o = sl.b;
    o.attacker = aad ? (void*)mem::ReadOr<uintptr_t>(aad + 4, 0) : nullptr;
    o.target = (void*)HandleEnt(mem::ReadOr<uintptr_t>(sc + 0x1B8, 0));
    o.weapon = local ? (void*)HandleEnt(mem::ReadOr<uintptr_t>(local + 0x60, 0)) : nullptr;
    o.weaponType = mem::ReadOr<uint32_t>(sc + 0x1D8, 0);
    o.a3 = (uint8_t)a3; o.a4 = (uint8_t)a4; o.a5 = (uint8_t)a5; o.us = clock::NowUs();
    sl.seq.store(i + 1, std::memory_order_release);
    g_origBlood(scope, edx, a3, a4, a5);
}

void Release(uint32_t h) { ((void(__thiscall*)(void*))0x016A8F70)(&h); }   // the handle temporary's release (0x016A8F70)
void AddRef(uint32_t h) { _InterlockedIncrement((volatile long*)(uintptr_t)(h + 4)); }   // `lock xadd [h+4], 1` (0x0182C555)

}  // namespace

bool InstallWatch() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kStart[7] = { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x0C };   // push ebp; mov ebp,esp; push esi; mov esi,[ebp+0Ch]
    static const uint8_t kBlood[6] = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08 };         // push ebx; mov ebx,esp; sub esp,8
    const bool a = hooks::FunctionHook("hitfx", "HumanFxPackStartFX", 0x01260540, kStart, sizeof(kStart), (void*)&MyStartFx,
                                       (void**)&g_origStart);
    const bool b = hooks::FunctionHook("hitfx", "FightScopeSpawnBlood", 0x0182C0F0, kBlood, sizeof(kBlood), (void*)&MyBlood,
                                       (void**)&g_origBlood);
    s_done = a && b ? 1 : 0;
    return s_done == 1;
}

int DrainBlood(Blood* out, int cap) {
    int n = 0;
    while (n < cap) {
        Slot& sl = g_ring[g_tail % kRing];
        if (sl.seq.load(std::memory_order_acquire) != g_tail + 1) break;
        out[n++] = sl.b;
        ++g_tail;
    }
    const uint32_t head = g_head.load(std::memory_order_relaxed);
    if (head - g_tail > kRing) g_tail = head - kRing;
    return n;
}

void Watch(int slot, void* body) {
    if (slot < 0 || slot >= kWatch) return;
    if (g_body[slot].load(std::memory_order_relaxed) != (uintptr_t)body)
        for (auto& c : g_cnt[slot]) c.store(0, std::memory_order_relaxed);
    g_body[slot].store((uintptr_t)body, std::memory_order_relaxed);
}

FxCount Counts(int slot) {
    if (slot < 0 || slot >= kWatch) return FxCount{};
    return FxCount{ g_cnt[slot][0].load(), g_cnt[slot][1].load(), g_cnt[slot][2].load(), g_cnt[slot][3].load() };
}

uint32_t LastHitGetter() { return g_lastGetter.load(std::memory_order_relaxed); }
uint32_t HitTotal() { return g_hitTotal.load(std::memory_order_relaxed); }

void* WeaponOf(void* human) {
    const uintptr_t hg = human ? mem::ReadOr<uintptr_t>((uintptr_t)human + 0x720, 0) : 0;
    if (!hg || mem::Vtable((void*)hg) != 0x026E8AE8u) return nullptr;
    const uintptr_t local = mem::ReadOr<uintptr_t>(hg + 8, 0);   // the scope's +4 (see hitfx.h)
    return local ? (void*)HandleEnt(mem::ReadOr<uintptr_t>(local + 0x60, 0)) : nullptr;
}

namespace {
// StartFX(&h, src, tgt, getter): the FX resource comes from src's HumanFXPack (0x01260540: a component of src, its +0xF0
// handle, type-checked by 0x01217460) and is attached to tgt (0x0124FEC0 -> 0x00692C70). Bit 1: an FX instance (it has a
// manager) got the hit position.
int StartAt(void* src, void* tgt, uint32_t getter, float* pos) {
    uint32_t h = 0;
    ((void*(__cdecl*)(void*, void*, void*, uint32_t))0x01260540)(&h, src, tgt, getter);
    if (!h) return 0;
    int done = 0;
    AddRef(h);
    void* mgr = ((void*(__cdecl*)(uint32_t))0x006802B0)(h);
    if (mgr) { AddRef(h); ((void(__thiscall*)(void*, uint32_t, uint32_t, float*))0x0067CE70)(mgr, h, kFxPosition, pos); done = 1; }
    Release(h);
    return done;
}
}  // namespace

int Replay(void* attacker, void* target, void* weapon, uint32_t weaponType, uint8_t a3, uint8_t a5, void* packFallback) {
    // review 2026-12-05: bodies from the owned table / puppet can be mid-teardown (a world reload, a freed guard): StartFX
    // walks src's components, so every entity handed to the engine is checked live first
    if (!attacker || !target || !npc::Alive(attacker) || !npc::Alive(target)) return 0;
    if (packFallback && !npc::Alive(packFallback)) packFallback = nullptr;
    if (weapon && !npc::Alive(weapon)) weapon = nullptr;   // the sound then comes from the attacker
    int done = 0;
    // pos = GetFXPositionOnTarget (0x0181DD20): the target's global matrix translation (its `e+0x10` matrix when e+8 is
    // null, else sub_6BC3A0's), w 0, + 1.4 m z. Read as engine/npc Position does (m_GlobalMatrix.M41): the top-level case.
    alignas(16) float pos[4] = {};
    if (!npc::Position(target, pos)) return 0;
    pos[2] += 1.4f; pos[3] = 0.0f;
    const uint32_t getter = a3 ? kGetTargetKill : kGetTarget;
    done |= StartAt(target, target, getter, pos);   // as SpawnBlood: the target's own pack
    // FX relay 2 (2026-12-01): a puppet target gave no FX instance from its own pack (4 of 4); the caller's fallback (our
    // own player: the same character's pack the native hit used) supplies it, attached to the same target
    if (!(done & 1) && packFallback && packFallback != target && StartAt(packFallback, target, getter, pos)) done |= 1 | 8;
    if (a5) {
        alignas(16) uint32_t si[8] = {};
        ((void(__thiscall*)(void*))0x006F79A0)(si);
        void* by = (weaponType == 0 || weaponType == 11 || !weapon) ? attacker : weapon;
        const uintptr_t set = (uintptr_t)((void*(__cdecl*)(uint32_t, void*, void*))0x00F9DDA0)(weaponType, by, attacker);
        if (set) {
            const uintptr_t base = set + (a3 ? 0x6A0u : 0x6B8u);
            si[0] = mem::ReadOr<uint32_t>(base, 0);
            si[2] = mem::ReadOr<uint32_t>(base + 8, 0);
            si[3] = mem::ReadOr<uint32_t>(base + 0xC, 0);
            si[4] = mem::ReadOr<uint32_t>(base + 0x10, 0);
            si[5] = mem::ReadOr<uint32_t>(base + 0x14, 0);
            done |= 4;
            ((void(__thiscall*)(void*, void*))0x006FC9A0)(si, target);   // only with a set (relay 2: no set, nothing to play)
            done |= 2;
        }
        ((void(__thiscall*)(void*))0x006F8E80)(si);
    }
    return done;
}

}  // namespace v2::engine::hitfx

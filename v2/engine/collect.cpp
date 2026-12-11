// engine/collect (collect.h): the collectible probe (two observe-only hooks), the census (heap scan), tick helpers.
#include "collect.h"
#include "coord.h"

#include <cmath>
#include "../core/clock.h"
#include "../core/hooks.h"
#include "../core/mem.h"
#include "scimitar/ManagedObject.h"
#include "scimitar/World.h"
#include "scimitar/Entity.h"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstring>

namespace v2::engine::collect {
namespace {

constexpr uint32_t kVtChest = 0x0272BF68u, kVtSpawned = 0x026F7290u, kVtPage = 0x026FA2B8u, kVtDomino = 0x026F0AF0u,
                   kVtSupply = 0x026F76E0u, kVtSpawnedInteract = 0x027135E8u, kVtConcrete = 0x02687960u,
                   kVtCollectable = 0x02716B00u;
constexpr uint32_t kVtChestEvent = 0x02687938u;   // GcLCollectableChestEvent (class 0x0289A5E8)
constexpr uint32_t kGlobCollected = 0x04E2725Cu, kGlobLost = 0x04E27260u, kGlobItem = 0x04E27264u, kGlobChestOpen = 0x04E3D478u;

// ---- the funnel watch: sub_A00FD0 ----------------------------------------------------------------------------------
typedef int(__thiscall* Deliver_t)(void*, void*, void*, int);
Deliver_t g_origDeliver = nullptr;
typedef int(__thiscall* Add_t)(void*, int, int, int, int, int);
Add_t g_origAdd = nullptr;

constexpr uint32_t kRing = 512;
struct FSlot { std::atomic<uint32_t> seq{0}; Fire f; };
struct ASlot { std::atomic<uint32_t> seq{0}; Add a; };
FSlot g_fr[kRing]; std::atomic<uint32_t> g_fHead{0}; uint32_t g_fTail = 0;
ASlot g_ar[kRing]; std::atomic<uint32_t> g_aHead{0}; uint32_t g_aTail = 0;
std::atomic<uint32_t> g_dropped{0};

inline uint16_t Glob16(uint32_t a) { return (uint16_t)mem::ReadOr<uint32_t>(a, 0); }

bool Interesting(uint32_t vt) { return KindOf(vt) != kNone; }

// Our caller's caller: the 4 callers of sub_A00FD0 keep an ebp frame (push ebp; mov ebp, esp at 0x00A014A0 and the
// others), and the detour is entered with their ebp unchanged.
__declspec(noinline) uint32_t CallerRet2(uint32_t callerEbp) { return mem::ReadOr<uint32_t>(callerEbp + 4, 0); }

int __fastcall MyDeliver(void* rt, void*, void* ev, void* owner, int arg) {
    uint32_t callerEbp;
    __asm { mov eax, [ebp] }   // our frame's saved ebp = the caller's ebp (MSVC keeps an ebp frame in a function with __asm)
    __asm { mov callerEbp, eax }
    uint32_t ovt = 0, evo = 0, evt = 0; uint16_t idx = 0, fl = 0;
    bool take = false;
    if (owner && ev) {
        ovt = mem::ReadOr<uint32_t>((uintptr_t)owner, 0);
        idx = mem::ReadOr<uint16_t>((uintptr_t)ev + 0xC, 0); fl = mem::ReadOr<uint16_t>((uintptr_t)ev + 0xE, 0);
        if (fl & 1) { evo = mem::ReadOr<uint32_t>((uintptr_t)ev, 0); evt = evo ? mem::ReadOr<uint32_t>(evo, 0) : 0; }
        take = Interesting(ovt) || evt == kVtChestEvent;
        if (!take && !(fl & 1) && idx) {
            const uint16_t c = Glob16(kGlobCollected), l = Glob16(kGlobLost), it = Glob16(kGlobItem);
            take = (c && idx == c) || (l && idx == l) || (it && idx == it);
        }
    }
    if (take) {
        const uint32_t i = g_fHead.fetch_add(1, std::memory_order_relaxed);
        FSlot& s = g_fr[i % kRing];
        Fire& f = s.f;
        f.owner = owner; f.ownerVt = ovt; f.idx = idx; f.flags = fl; f.evObj = evo; f.evVt = evt; f.arg = arg;
        memset(f.evBytes, 0, sizeof(f.evBytes));
        if (evo) mem::Read((const void*)(uintptr_t)evo, f.evBytes, sizeof(f.evBytes));
        f.ret = (uint32_t)(uintptr_t)_ReturnAddress(); f.ret2 = CallerRet2(callerEbp);
        f.tid = GetCurrentThreadId(); f.us = clock::NowUs();
        s.seq.store(i + 1, std::memory_order_release);
    }
    return g_origDeliver(rt, ev, owner, arg);
}

int __fastcall MyAdd(void* h, void*, int count, int type, int a, int b, int c) {
    const uint32_t hv = mem::ReadOr<uint32_t>((uintptr_t)h, 0);
    const uint32_t ret = (uint32_t)(uintptr_t)_ReturnAddress();
    const int r = g_origAdd(h, count, type, a, b, c);
    const uint32_t i = g_aHead.fetch_add(1, std::memory_order_relaxed);
    ASlot& s = g_ar[i % kRing];
    s.a = Add{ hv, count, type, a, b, c, r, ret, GetCurrentThreadId(), clock::NowUs() };
    s.seq.store(i + 1, std::memory_order_release);
    return r;
}

template <class S, class T>
int DrainRing(S* ring, std::atomic<uint32_t>& head, uint32_t& tail, T* out, int cap, T S::*field) {
    int n = 0;
    const uint32_t h = head.load(std::memory_order_relaxed);
    if (h - tail > kRing) { g_dropped.fetch_add(h - kRing - tail, std::memory_order_relaxed); tail = h - kRing; }
    while (n < cap) {
        S& s = ring[tail % kRing];
        if (s.seq.load(std::memory_order_acquire) != tail + 1) break;
        out[n++] = s.*field;
        ++tail;
    }
    return n;
}

// ---- census -------------------------------------------------------------------------------------------------------
volatile LONG g_scan = 0;   // 0 idle, 1 running, 2 done
Obj g_objs[kMaxObjs]; volatile LONG g_nObjs = 0;

bool ConcreteVt(uint32_t v) {
    return v == kVtChest || v == kVtSpawned || v == kVtPage || v == kVtDomino || v == kVtSupply || v == kVtSpawnedInteract;
}

DWORD WINAPI Scan(void*) {
    int n = 0;
    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t a = 0x10000;
    static uint8_t buf[0x10000];
    while (a < 0x7FFF0000u && n < kMaxObjs && VirtualQuery((void*)a, &mbi, sizeof(mbi))) {
        const uintptr_t base = (uintptr_t)mbi.BaseAddress, size = mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && (mbi.Protect == PAGE_READWRITE)) {
            for (uintptr_t off = 0; off < size && n < kMaxObjs; off += sizeof(buf)) {
                const size_t len = (size - off) < sizeof(buf) ? (size_t)(size - off) : sizeof(buf);
                if (!mem::Read((const void*)(base + off), buf, len)) continue;
                for (size_t i = 0; i + 0x80 <= len && n < kMaxObjs; i += 4) {
                    uint32_t v; memcpy(&v, buf + i, 4);
                    if (v == kVtCollectable) {
                        uint32_t c; memcpy(&c, buf + i + 0x70, 4);   // ConcreteLogic (+0x70, deserialiser 0x1A24150)
                        const uint32_t cvt = c ? mem::ReadOr<uint32_t>(c, 0) : 0;
                        if (ConcreteVt(cvt)) g_objs[n++] = Obj{ (uint32_t)(base + off + i), v, c };
                    } else if (ConcreteVt(v)) {
                        uint32_t rt; memcpy(&rt, buf + i + 0x20, 4);  // the statechart runtime (sub_A014A0: mov ecx,[ecx+20h])
                        if (rt && rt >= 0x10000) g_objs[n++] = Obj{ (uint32_t)(base + off + i), v, 0 };
                    }
                }
            }
        }
        a = base + size;
        if (!size) break;
    }
    InterlockedExchange(&g_nObjs, n);
    InterlockedExchange(&g_scan, 2);
    return 0;
}

}  // namespace

Kind KindOf(uint32_t vt) {
    switch (vt) {
    case kVtChest: return kChest; case kVtSpawned: return kSpawned; case kVtPage: return kPage; case kVtDomino: return kDomino;
    case kVtSupply: return kSupply; case kVtSpawnedInteract: return kSpawnedInteract; case kVtConcrete: return kConcrete;
    case kVtCollectable: return kCollectable; default: return kNone;
    }
}
const char* KindName(Kind k) {
    static const char* n[] = { "none", "chest", "spawned", "page", "domino", "supply", "spawnedInteract", "concrete", "collectable", "other" };
    return k <= kOther ? n[k] : "?";
}

bool InstallProbe() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kDeliver[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10 };   // 0x00A00FD0: push ebp; mov ebp,esp; sub esp,10h
    static const uint8_t kAdd[6] = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08 };       // 0x019DB360: push ebx; mov ebx,esp; sub esp,8
    const bool d = hooks::FunctionHook("collect", "StatechartDeliver", 0x00A00FD0, kDeliver, sizeof(kDeliver), (void*)&MyDeliver, (void**)&g_origDeliver);
    const bool a = hooks::FunctionHook("collect", "InventoryAdd", 0x019DB360, kAdd, sizeof(kAdd), (void*)&MyAdd, (void**)&g_origAdd);
    s_done = (d && a) ? 1 : 0;
    return s_done == 1;
}

int DrainFires(Fire* out, int cap) { return DrainRing(g_fr, g_fHead, g_fTail, out, cap, &FSlot::f); }
int DrainAdds(Add* out, int cap) { return DrainRing(g_ar, g_aHead, g_aTail, out, cap, &ASlot::a); }
uint32_t ProbeDropped() { return g_dropped.load(std::memory_order_relaxed); }
uint16_t TrigCollected() { return Glob16(kGlobCollected); }
uint16_t TrigLost() { return Glob16(kGlobLost); }
uint16_t TrigItemCollected() { return Glob16(kGlobItem); }
uint16_t TrigChestOpen() { return Glob16(kGlobChestOpen); }

void StartCensus() {
    if (InterlockedCompareExchange(&g_scan, 1, 0) != 0 && InterlockedCompareExchange(&g_scan, 1, 2) != 2) return;
    if (HANDLE h = CreateThread(nullptr, 0, &Scan, nullptr, 0, nullptr)) CloseHandle(h);
    else InterlockedExchange(&g_scan, 0);
}
bool CensusDone(int* n) {
    if (g_scan != 2) return false;
    if (n) *n = g_nObjs;
    return true;
}
const Obj* CensusObjs() { return g_objs; }

namespace {
bool g_coordEntity = false;
// A concrete collectible's entity through the gameplay-coordinator chain (engine/coord.h): entity +0x60[] ->
// GameplayCoordinatorComponent +0x60 -> coordinator +0x64 -> GcLCollectable (0x02716B00) +0x70 ConcreteLogic
// (deserialiser 0x1A24150, ops/evidence/world-state-tod-collectables-coord-2026-11-27.md). For the kinds whose class has
// no Entity field: the supply drop (its +0xCC is TargetFX, docs/v2/re/world-objects.md addendum 2026-12-11) and the
// domino. UNVERIFIED live that these entities carry a coordinator component. Cached 500 ms. Game tick only.
uint32_t EntityViaCoord(uint32_t concrete) {
    static coord::Logic s_l[256]; static int s_n = 0; static int64_t s_at = -1;
    const int64_t now = clock::NowUs();
    if (s_at < 0 || now - s_at > 500000) { s_n = coord::Collect(s_l, 256, kVtCollectable); s_at = now; }
    for (int i = 0; i < s_n; ++i)
        if (mem::ReadOr<uint32_t>((uintptr_t)s_l[i].logic + 0x70, 0) == concrete) return (uint32_t)(uintptr_t)s_l[i].ent;
    return 0;
}
}  // namespace

void SetCoordEntity(bool on) { g_coordEntity = on; }

uint32_t EntityOf(void* concrete, uint32_t vt) {
    if (g_coordEntity && (vt == kVtSupply || vt == kVtDomino)) return EntityViaCoord((uint32_t)(uintptr_t)concrete);
    uint32_t off = 0;
    if (vt == kVtChest) off = 0xC0;                                   // ChestEntity (reflection; sub_1C64790 reads +0xC0)
    else if (vt == kVtSpawned || vt == kVtSpawnedInteract) off = 0xE8; // CollectableEntity (reflection; UNVERIFIED for SpawnedInteractable)
    else if (vt == kVtPage) off = 0x144;   // the one Entity handle in GcLCollectablePage (S-collect run 5 census scan; UNVERIFIED name)
    else return 0;
    const uint32_t h = mem::ReadOr<uint32_t>((uintptr_t)concrete + off, 0);
    return h ? (uint32_t)(uintptr_t)mem::HandleObject((const void*)(uintptr_t)h) : 0;
}

bool EntPos(uint32_t ent, float out[3]) { return ent && mem::Read(&((const Entity*)(uintptr_t)ent)->m_GlobalMatrix.M41, out, 12); }

int EntityScan(const void* obj, uint32_t len, uint32_t out[][2], int cap) {
    constexpr uint32_t kVtEntity = 0x01E4CE90u;   // Entity (engine/spawnkey.cpp, v1 StaticKey)
    uint32_t buf[0x380 / 4];
    if (len > sizeof(buf)) len = sizeof(buf);
    if (!obj || !mem::Read(obj, buf, len)) return 0;
    int n = 0;
    for (uint32_t i = 1; i < len / 4 && n < cap; ++i) {
        const uint32_t v = buf[i];
        if (v < 0x10000u || (v & 3)) continue;
        if (mem::ReadOr<uint32_t>(v, 0) == kVtEntity) { out[n][0] = i * 4; out[n][1] = v; ++n; continue; }
        const uint32_t e = (uint32_t)(uintptr_t)mem::HandleObject((const void*)(uintptr_t)v);
        if (e && mem::ReadOr<uint32_t>(e, 0) == kVtEntity) { out[n][0] = (i * 4) | 0x80000000u; out[n][1] = e; ++n; }
    }
    return n;
}

uint32_t SizeOf(uint32_t vt) {   // ops/tools/known.py class sizes
    switch (vt) {
    case kVtChest: return 0x370; case kVtSpawned: return 0x140; case kVtPage: return 0x1A0; case kVtDomino: return 0x98;
    case kVtSupply: return 0x130; case kVtSpawnedInteract: return 0x370; case kVtConcrete: return 0x88; case kVtCollectable: return 0x7C;
    default: return 0;
    }
}

int SpecPos(void* concrete, uint32_t vt, float out[3], uint32_t* anchorVt) {
    constexpr uint32_t kVtSpawnPosStatic = 0x01E5F428u;   // SpawnPositionStaticParams (class map)
    if (anchorVt) *anchorVt = 0;
    if (vt != kVtSpawned || !concrete || mem::ReadOr<uint32_t>((uintptr_t)concrete, 0) != vt) return 0;
    const uint32_t pp = mem::ReadOr<uint32_t>((uintptr_t)concrete + 0x88 + 0x28, 0);   // spec (+0x88) -> position params (+0x28)
    if (!pp || mem::ReadOr<uint32_t>(pp, 0) != kVtSpawnPosStatic) return 0;
    float l[3];
    if (!mem::Read((const void*)(uintptr_t)(pp + 0x10), l, 12) || !std::isfinite(l[0] + l[1] + l[2])) return 0;
    const uint32_t h = mem::ReadOr<uint32_t>(pp + 0x30, 0);   // sub_69D090: mov ecx,[this+30h]
    const uint32_t a = h ? (uint32_t)(uintptr_t)mem::HandleObject((const void*)(uintptr_t)h) : 0;
    if (!a) { memcpy(out, l, 12); return 3; }
    if (anchorVt) *anchorVt = mem::ReadOr<uint32_t>(a, 0);
    if (mem::ReadOr<uint32_t>(a + 8, 1)) return 2;           // a parent: sub_6BC3A0 builds the frame (not called here)
    float m[16];
    if (!mem::Read((const void*)(uintptr_t)(a + 0x10), m, sizeof(m))) return 0;
    for (int j = 0; j < 3; ++j) out[j] = l[0] * m[0 + j] + l[1] * m[4 + j] + l[2] * m[8 + j] + m[12 + j];
    return std::isfinite(out[0] + out[1] + out[2]) ? 1 : 0;
}

bool OwnerPos(void* concrete, uint32_t vt, float out[3]) {
    if (!concrete || mem::ReadOr<uint32_t>((uintptr_t)concrete, 0) != vt) return false;
    if (vt == kVtSpawned) { const int f = SpecPos(concrete, vt, out, nullptr); if (f == 1 || f == 3) return true; }
    return EntPos(EntityOf(concrete, vt), out);
}

uint64_t PosKey(const float p[3]) {
    auto q = [](float v) -> uint64_t { return (uint16_t)(int16_t)std::lround(v * 4.0f); };
    return q(p[0]) << 32 | q(p[1]) << 16 | q(p[2]);
}

uint32_t PlayerEntity() {
    World* w = World::GetCurrentWorld();
    return w ? (uint32_t)(uintptr_t)w->GetPlayer() : 0;
}

uint32_t InventoryHandle(uint32_t ent) {
    const uint32_t c = ent ? mem::ReadOr<uint32_t>(ent + 0xE8, 0) : 0;
    return c ? mem::ReadOr<uint32_t>(c + 0x1C, 0) : 0;
}

bool FireTrigger(void* owner, uint32_t vt, uint16_t idx) {
    using PostFn = int(__thiscall*)(void*, uint32_t, int);   // sub_A014A0: arg_0 u16 trigger (pushed as a dword), arg_4 context
    if (!owner || !idx || !mem::Readable(owner, 0x24) || mem::ReadOr<uint32_t>((uintptr_t)owner, 0) != vt) return false;
    if (!mem::ReadOr<uint32_t>((uintptr_t)owner + 0x20, 0)) return false;   // no runtime: sub_A014A0 would read [0+20h]
    ((PostFn)0x00A014A0u)(owner, idx, 0);
    return true;
}

}  // namespace v2::engine::collect

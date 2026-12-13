// engine/spawnkey (spawnkey.h): v1's spawn-key capture, ported. Rings are multi-producer (any spawning thread),
// single-consumer (the game tick); a slot is published by writing its key field (req / ent) last.
#include "spawnkey.h"
#include "../core/hooks.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../core/config.h"

#include <windows.h>
#include <cmath>
#include <cstring>

namespace v2::engine::spawnkey {
namespace {

constexpr uint32_t kVtPosStatic = 0x01E5F428u;   // SpawnPositionStaticParams (v1 spawn_census.cpp:437)
constexpr uint32_t kVtEntity = 0x01E4CE90u;      // Entity (v1 StaticKey :594)

// ---- detour side (any thread: reads and ring writes only) ------------------------------------------------------------
struct Cap { volatile uintptr_t req; uintptr_t item, ctx, owner; uint8_t ours; };   // factory (+ source setter): request -> spec
struct RK  { volatile uintptr_t req; uint64_t key; uint8_t kind; uintptr_t item, ctx, owner; uint8_t ours; };   // submit
struct EK  { volatile uintptr_t ent; uint64_t key; uint8_t kind; uint32_t gen; uint8_t haveReq; uintptr_t req, item; };   // built
constexpr int kCap = 1024, kRK = 2048, kEK = 2048;
Cap g_cap[kCap]; volatile LONG g_capPos = 0;
RK  g_rk[kRK];   volatile LONG g_rkPos = 0;
EK  g_ek[kEK];   volatile LONG g_ekPos = 0;
volatile LONG s_fac = 0, s_req = 0, s_reqKeyed = 0, s_reqOther = 0, s_built = 0, s_builtNoReq = 0;

using FacFn = uintptr_t(__thiscall*)(void*, uintptr_t, uintptr_t);
using SubmitFn = char(__thiscall*)(void*);
using SrcFn = void(__thiscall*)(void*, uintptr_t, uint32_t, uint32_t);
FacFn    g_origFac = nullptr;
SubmitFn g_origSubmit = nullptr;
SrcFn    g_origSrc = nullptr;
__declspec(thread) int t_ours = 0;                // engine/spawnlib's own submit is running on this thread
volatile uintptr_t g_ourReq = 0;
OurReqFn volatile g_obsOurs = nullptr;            // SetObservers (init only)
BuiltFn  volatile g_obsBuilt = nullptr;
void*    g_origSet = nullptr;
bool     g_installed = false;

// Position params classes (ops/evidence/class-info-map.tsv). All share SpawnPositionParams' layout: local point +0x10,
// +0x20 a second vector, anchor handle +0x30, flags byte +0x38 (sub_6963E0 / sub_6ABE20 copy +0x10/+0x20 to +0x40/+0x50),
// and the static class's world point is anchor matrix x local, or local without an anchor (sub_69D090).
// Measured 2026-11-29 (S-identity runs 3-4, Havana): static points can fall on a 0.5 m cell edge (the copies' keys then
// differ by one cell: Near() matches them), and blob specs (BulkAI-style) differ between copies for the same pair of
// bodies (host (33.5, -97.5) vs guest (25, -94.5)): each copy picks its own spec, so a blob key is a hint, not an id.
constexpr uint32_t kVtPos[5] = { 0x01E5F428u,    // 0 SpawnPositionStaticParams
                                 0x01E5F488u,    // 1 SpawnPositionVolumeParams
                                 0x0270FC58u,    // 2 SpawnPositionBlobParams
                                 0x026CB638u,    // 3 SpawnPositionNavigationTargetParams
                                 0x01E5F3C8u };  // 4 SpawnPositionParams (the base)
volatile LONG s_cls[6] = {}, s_kind[5] = {};      // requests by class (5 = no params / unknown class) and kind

uint64_t KeyOf(int cls, const float* w) {   // class + 1 in the top nibble, then x, y, z on a 0.5 m grid (20 bits each)
    const int32_t q[3] = { (int32_t)floorf(w[0] * 2.f), (int32_t)floorf(w[1] * 2.f), (int32_t)floorf(w[2] * 2.f) };
    return ((uint64_t)(cls + 1) << 60) | ((uint64_t)(q[0] & 0xFFFFF) << 40) | ((uint64_t)(q[1] & 0xFFFFF) << 20) | (uint64_t)(q[2] & 0xFFFFF);
}

// The spec's spawner point (v1 SpawnPoint, generalised to every position class): kind and, for kStatic, the key.
uint8_t SpecKey(uintptr_t spec, uint64_t* key) {
    *key = 0;
    const uintptr_t pos = mem::ReadOr<uintptr_t>(spec + 0x28, 0);
    const uint32_t vt = pos ? mem::ReadOr<uint32_t>(pos, 0) : 0;
    int cls = 5;
    for (int i = 0; i < 5; ++i) if (vt == kVtPos[i]) { cls = i; break; }
    InterlockedIncrement(&s_cls[cls]);
    if (cls == 5) return kNoPos;
    float loc[3];
    if (!mem::Read((const void*)(pos + 0x10), loc, sizeof(loc))) return kNoPos;
    const uintptr_t hc = mem::ReadOr<uintptr_t>(pos + 0x30, 0);
    const uintptr_t e = hc ? mem::ReadOr<uintptr_t>(hc, 0) : 0;
    if (!e) { *key = KeyOf(cls, loc); return kStatic; }   // no anchor: the local point is the world point (sub_69D090)
    if (mem::ReadOr<uintptr_t>(e + 8, 1) != 0) return kParent;
    float m[16];
    if (!mem::Read((const void*)(e + 0x10), m, sizeof(m))) return kNoPos;
    if (mem::ReadOr<uint32_t>(e, 0) != kVtEntity) return kOtherAnchor;
    float w[3];
    for (int j = 0; j < 3; ++j) w[j] = loc[0] * m[0 + j] + loc[1] * m[4 + j] + loc[2] * m[8 + j] + m[12 + j];
    *key = KeyOf(cls, w);
    return kStatic;
}

uintptr_t __fastcall DetFac(void* self, void*, uintptr_t ctx, uintptr_t item) {
    const uintptr_t req = g_origFac(self, ctx, item);
    InterlockedIncrement(&s_fac);
    if (req) {
        Cap& c = g_cap[(InterlockedIncrement(&g_capPos) - 1) & (kCap - 1)];
        c.req = 0; c.item = item; c.ctx = ctx; c.owner = 0; c.ours = t_ours ? 1 : 0; c.req = req;
        if (t_ours) { g_ourReq = req; if (OurReqFn f = g_obsOurs) f(req); }
    }
    return req;
}

// sub_79C6C0(req, owner, id lo, id hi), thiscall retn 0Ch: req+0x0C = owner (v1 DetSrc, spawn_census.cpp:252-263).
void __fastcall DetSrc(void* req, void*, uintptr_t owner, uint32_t lo, uint32_t hi) {
    g_origSrc(req, owner, lo, hi);
    const LONG pos = g_capPos;
    for (int i = 0; i < 64; ++i) { Cap& c = g_cap[(pos - 1 - i) & (kCap - 1)]; if (c.req == (uintptr_t)req) { c.owner = owner; break; } }
}

// Phase 4a (sync/ships): with the guest's flag on, the engine's own naval spawn requests are declined: request+0x0C is
// the owner (set by sub_79C6C0), vtable 0x02708E80 = the naval owner (v1 spawn_census.cpp:602-623 GuestNoShipTraffic,
// T1 PASS; returning 0 is the request's own "no", as v1 DisableSpawns does). Our own submits pass.
std::atomic<int>* g_navalDecline = nullptr;
volatile LONG s_navalDeclined = 0, s_herderPassed = 0;
// [Coop] DeclineShipsOnly (docs/v2/re/ship-population.md F1, npc-spawning.md): the owner vtable 0x02708E80 is the
// CrowdHerder's owner interface (ctor sub_1977A60: vt 0x02708F04, +8 = 0x02708E80), whose unspawn sub_195F160 counts ship
// members (+0x130) and non-ship members (+0x12C) apart: declining by owner alone also declines its non-ship spawns.
// With the flag, only a request whose spec is an AI ship spec (spec vt 0x01E4A278, +0x32 count, +0x2C[0] params vt
// 0x0270A538, the test spawnlib's IsShipSpec makes) is declined; a request whose spec was not captured still is.
bool ShipSpec(uintptr_t spec) {
    if (mem::ReadOr<uint32_t>(spec, 0) != 0x01E4A278u || mem::ReadOr<uint16_t>(spec + 0x32, 0) == 0) return false;
    const uintptr_t arr = mem::ReadOr<uintptr_t>(spec + 0x2C, 0);
    const uintptr_t p0 = arr ? mem::ReadOr<uintptr_t>(arr, 0) : 0;
    return p0 && mem::ReadOr<uint32_t>(p0, 0) == 0x0270A538u;
}
// A request declined here: sub_569560 ignores Spawn's 0 (0x00569599) and nothing frees the request: the factory's
// sub_5B06B0 put it in the spec's current-request slot (sub_4EDF60 at 0x005B06C8: spec+0x3C = req, the old pointer is only
// replaced), where it stays at state 1 (sub_79C6C0) until the spec's next submit replaces it.

char __fastcall DetSubmit(void* reqv, void*) {
    const uintptr_t req = (uintptr_t)reqv;
    const LONG pos = g_capPos;
    uintptr_t item = 0, ctx = 0, owner = 0; uint8_t ours = 0;
    for (int i = 0; i < 64; ++i) { const Cap& c = g_cap[(pos - 1 - i) & (kCap - 1)]; if (c.req == req) { item = c.item; ctx = c.ctx; owner = c.owner; ours = c.ours; break; } }
    if (item) {
        uint64_t key = 0;
        const uint8_t kind = SpecKey(item, &key);
        InterlockedIncrement(&s_kind[kind < 5 ? kind : 0]);
        RK& r = g_rk[(InterlockedIncrement(&g_rkPos) - 1) & (kRK - 1)];
        r.req = 0; r.key = key; r.kind = kind; r.item = item; r.ctx = ctx; r.owner = owner; r.ours = ours; r.req = req;
        InterlockedIncrement(&s_req);
        InterlockedIncrement(key ? &s_reqKeyed : &s_reqOther);
    }
    if (!ours && !t_ours && g_navalDecline && g_navalDecline->load(std::memory_order_acquire)) {
        const uintptr_t o = mem::ReadOr<uintptr_t>(req + 0x0C, 0);
        if (o && mem::ReadOr<uint32_t>(o, 0) == 0x02708E80u) {
            // [Coop] CivilianRelay: the guest needs its own crowd bodies to carry the host's civilians
            if ((Cfg().declineShipsOnly || (Cfg().civilianRelay && Cfg().guards == 2)) && item && !ShipSpec(item)) { InterlockedIncrement(&s_herderPassed); return g_origSubmit(reqv); }
            InterlockedIncrement(&s_navalDeclined);
            return 0;
        }
    }
    return g_origSubmit(reqv);
}

extern "C" void __cdecl NoteBuilt(const uint32_t* esp) {   // esp[1] = request, esp[2] = the built entity (v1 DetSet)
    const uintptr_t req = esp[1], ent = esp[2];
    if (!req || !ent) return;
    if (BuiltFn f = g_obsBuilt) f(req, ent);   // before the owner callbacks (engine/spawnlib's owner swap)
    InterlockedIncrement(&s_built);
    const LONG pos = g_rkPos;
    for (int i = 0; i < kRK; ++i) {
        const RK& r = g_rk[(pos - 1 - i) & (kRK - 1)];
        if (r.req != req) continue;
        EK& e = g_ek[(InterlockedIncrement(&g_ekPos) - 1) & (kEK - 1)];
        e.ent = 0; e.key = r.key; e.kind = r.kind; e.gen = tick::WorldGen(); e.haveReq = 1; e.req = req; e.item = r.item; e.ent = ent;
        return;
    }
    InterlockedIncrement(&s_builtNoReq);
}

__declspec(naked) void DetSet() {   // sub_5BC470 entry: [esp+4] = request, [esp+8] = built entity
    __asm {
        pushad
        lea  eax, [esp + 32]
        push eax
        call NoteBuilt
        add  esp, 4
        popad
        jmp  dword ptr [g_origSet]
    }
}

// ---- game tick side ---------------------------------------------------------------------------------------------------
struct Row { uintptr_t ent; uint64_t key; uint8_t kind; bool used; uint32_t seq; };   // seq: build order in this process
constexpr int kRows = 4096;           // open addressing, linear probe; rebuilt on overflow by dropping the oldest half
Row      g_rows[kRows];
int      g_nRows = 0;
LONG     g_read = 0;                  // EK ring position drained so far
uint32_t g_gen = 0, s_overwrites = 0, s_clears = 0;

size_t Slot(uintptr_t ent) { return (size_t)(((uint32_t)(ent >> 4) * 2654435761u) >> 20) & (kRows - 1); }

void Put(uintptr_t ent, uint64_t key, uint8_t kind, uint32_t seq) {
    if (g_nRows >= kRows * 3 / 4) { memset(g_rows, 0, sizeof(g_rows)); g_nRows = 0; ++s_clears; }   // rare: full table
    size_t i = Slot(ent);
    while (g_rows[i].used && g_rows[i].ent != ent) i = (i + 1) & (kRows - 1);
    if (g_rows[i].used) ++s_overwrites; else { g_rows[i].used = true; g_rows[i].ent = ent; ++g_nRows; }
    g_rows[i].key = key; g_rows[i].kind = kind; g_rows[i].seq = seq;
}

}  // namespace

bool Install() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kFac[6] = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08 };          // push ebp; mov ebp,esp; mov eax,[ebp+8]
    static const uint8_t kSub[5] = { 0x56, 0x8B, 0xF1, 0x8B, 0x06 };                // push esi; mov esi,ecx; mov eax,[esi]
    static const uint8_t kSet[7] = { 0x55, 0x8B, 0xEC, 0x53, 0x56, 0x8B, 0xF1 };    // push ebp; mov ebp,esp; push ebx; push esi; mov esi,ecx
    static const uint8_t kSrc[7] = { 0x55, 0x8B, 0xEC, 0x53, 0x8B, 0x5D, 0x10 };    // push ebp; mov ebp,esp; push ebx; mov ebx,[ebp+10h]
    const bool a = hooks::FunctionHook("spawnkey", "SpawnRequestFactory", 0x00F72ED0, kFac, sizeof(kFac), (void*)&DetFac, (void**)&g_origFac);
    const bool b = a && hooks::FunctionHook("spawnkey", "SpawningRequestSpawn", 0x0079B8D0, kSub, sizeof(kSub), (void*)&DetSubmit, (void**)&g_origSubmit);
    const bool c = b && hooks::FunctionHook("spawnkey", "SpawnClientAddBuilt", 0x005BC470, kSet, sizeof(kSet), (void*)&DetSet, &g_origSet);
    const bool d = c && hooks::FunctionHook("spawnkey", "SpawnRequestSetSource", 0x0079C6C0, kSrc, sizeof(kSrc), (void*)&DetSrc, (void**)&g_origSrc);
    // A refused later hook leaves the earlier ones installed (they only fill rings).
    g_installed = a && b && c && d;
    s_done = g_installed ? 1 : 0;
    return g_installed;
}

bool Installed() { return g_installed; }

void SetNavalDecline(std::atomic<int>* on) { g_navalDecline = on; }
uint32_t NavalDeclined() { return (uint32_t)s_navalDeclined; }
uint32_t HerderPassed() { return (uint32_t)s_herderPassed; }

void SetObservers(OurReqFn ours, BuiltFn built) { g_obsOurs = ours; g_obsBuilt = built; }

void SetOurSubmit(bool on) { t_ours = on ? 1 : 0; if (on) g_ourReq = 0; }
uintptr_t TakeOurRequest() { const uintptr_t r = g_ourReq; g_ourReq = 0; return r; }

int ReadSubmits(uint32_t* cursor, SubmitRec* out, int cap) {
    const LONG pos = g_rkPos;
    LONG c = (LONG)*cursor;
    if (pos - c > kRK) c = pos - kRK;
    int n = 0;
    for (; c < pos && n < cap; ++c) {
        const RK& r = g_rk[c & (kRK - 1)];
        const uintptr_t req = r.req;
        if (!req) break;   // claimed, not yet published
        out[n++] = SubmitRec{ req, r.item, r.owner, r.ctx, r.key, r.kind, r.ours };
    }
    *cursor = (uint32_t)c;
    return n;
}

int ReadBuilt(uint32_t* cursor, BuiltRec* out, int cap) {
    const LONG pos = g_ekPos;
    LONG c = (LONG)*cursor;
    if (pos - c > kEK) c = pos - kEK;
    int n = 0;
    for (; c < pos && n < cap; ++c) {
        const EK& e = g_ek[c & (kEK - 1)];
        const uintptr_t ent = e.ent;
        if (!ent) break;
        out[n++] = BuiltRec{ e.req, ent, e.item, e.gen };
    }
    *cursor = (uint32_t)c;
    return n;
}

namespace {
int32_t Field20(uint64_t k, int shift) { int32_t v = (int32_t)((k >> shift) & 0xFFFFF); return v & 0x80000 ? v - 0x100000 : v; }
}
bool Near(uint64_t a, uint64_t b, int cells) {
    if (!a || !b || (a >> 60) != (b >> 60)) return false;
    static const int kShift[3] = { 40, 20, 0 };
    for (int sh : kShift) { const int32_t d = Field20(a, sh) - Field20(b, sh); if (d > cells || d < -cells) return false; }
    return true;
}
void PointOf(uint64_t k, float out[3]) { out[0] = Field20(k, 40) * 0.5f; out[1] = Field20(k, 20) * 0.5f; out[2] = Field20(k, 0) * 0.5f; }
int ClassOf(uint64_t k) { return (int)(k >> 60) - 1; }

void Drain() {
    const uint32_t gen = tick::WorldGen();
    if (gen != g_gen) { memset(g_rows, 0, sizeof(g_rows)); g_nRows = 0; g_gen = gen; }
    const LONG pos = g_ekPos;
    if (pos - g_read > kEK) g_read = pos - kEK;   // the consumer fell behind a whole ring: the oldest are lost
    for (; g_read < pos; ++g_read) {
        const EK& e = g_ek[g_read & (kEK - 1)];
        const uintptr_t ent = e.ent;
        if (!ent) break;                      // claimed but not yet published: read it on the next tick
        if (e.gen != gen) continue;           // built in an older world
        Put(ent, e.key, e.kind, (uint32_t)g_read);
    }
}

bool Of(void* ent, uint64_t* key, uint8_t* kind, uint32_t* seq) {
    *key = 0; *kind = kNoPos; if (seq) *seq = 0;
    if (!ent) return false;
    size_t i = Slot((uintptr_t)ent);
    for (int n = 0; n < kRows && g_rows[i].used; ++n, i = (i + 1) & (kRows - 1))
        if (g_rows[i].ent == (uintptr_t)ent) { *key = g_rows[i].key; *kind = g_rows[i].kind; if (seq) *seq = g_rows[i].seq; return true; }
    return false;
}

// ---- [Coop] ClientLookupGuard (crash 0x005BC9F8, S-capture run 3, host, 2026-12-07) --------------------------------
// sub_5BC9D0 (thiscall(client, handleId, list), retn 8; IDA 2026-12-07, 8 callers: sub_431010 / 4310A0 / 4310F0 /
// 431140 / 431190 / 441EC0 / 5BEEA0 / 5C58E0): under the client's CS (client+4 holds the CRITICAL_SECTION pointer:
// sub_D587F0 / sub_AC6580 are EnterCriticalSection / LeaveCriticalSection on it), walks the request list (begin [list],
// u16 count at list+6; the built list client+0x24, appended by sub_5BC470) and returns the request whose entity handle
// (req+0x34: [h+8] >> 31 & [h]) is handleId, else 0. Run 3 read a request there with req+0x34 = 0. Same walk here, but a
// request whose handle is null or unreadable is skipped (it cannot be the one for a live entity) and noted for the tick.
namespace {
std::atomic<uint32_t> s_lookupSkipped{0};
constexpr int kSkipRing = 16;
LookupSkip g_skip[kSkipRing]; volatile LONG g_skipPos = 0; LONG g_skipRead = 0;
uintptr_t __fastcall MyLookup(uintptr_t client, void*, uint32_t id, const uintptr_t* list) {
    CRITICAL_SECTION* cs = *(CRITICAL_SECTION**)(client + 4);
    if (cs) EnterCriticalSection(cs);
    const uintptr_t* p = (const uintptr_t*)list[0];
    const uintptr_t* end = p + *(const uint16_t*)((const uint8_t*)list + 6);
    uintptr_t found = 0;
    for (; p != end; ++p) {
        const uintptr_t req = *p;
        const uintptr_t h = req ? mem::ReadOr<uintptr_t>(req + 0x34, 0) : 0;
        if (!h || !mem::Readable((const void*)h, 12)) {
            s_lookupSkipped.fetch_add(1, std::memory_order_relaxed);
            LookupSkip& s = g_skip[(InterlockedIncrement(&g_skipPos) - 1) & (kSkipRing - 1)];
            s.client = client; s.clientVt = mem::ReadOr<uint32_t>(client, 0); s.req = req; s.h = h;
            s.vt = mem::ReadOr<uint32_t>(req, 0); s.owner = mem::ReadOr<uint32_t>(req + 0x0C, 0);
            s.ownerVt = s.owner ? mem::ReadOr<uint32_t>(s.owner, 0) : 0; s.spec = mem::ReadOr<uint32_t>(req + 0x10, 0);
            s.state = mem::ReadOr<uint32_t>(req + 0x20, 0xFFFFFFFFu); s.type = mem::ReadOr<uint32_t>(req + 0x24, 0xFFFFFFFFu);
            s.owns = mem::ReadOr<uint8_t>(req + 0x31, 0xFF);
            continue;
        }
        const int32_t hi = *(const int32_t*)(h + 8);
        if (((uint32_t)(hi >> 31) & *(const uint32_t*)h) == id) { found = req; break; }
    }
    if (cs) LeaveCriticalSection(cs);
    return found;
}
void* g_origLookup = nullptr;   // never called: MyLookup is the whole function
}  // namespace

bool InstallLookupGuard() {
    static const uint8_t kPro[9] = { 0x55, 0x8B, 0xEC, 0x53, 0x56, 0x57, 0x8D, 0x79, 0x04 };   // push ebp; mov ebp,esp; push ebx/esi/edi; lea edi,[ecx+4]
    return hooks::FunctionHook("spawnkey", "client request lookup 5BC9D0 (null handle guard)", 0x005BC9D0, kPro, sizeof(kPro), (void*)&MyLookup, &g_origLookup);
}
uint32_t LookupSkipped() { return s_lookupSkipped.load(std::memory_order_relaxed); }
bool NextLookupSkip(LookupSkip* out) {   // game tick
    const LONG pos = g_skipPos;
    if (g_skipRead >= pos) return false;
    if (pos - g_skipRead > kSkipRing) g_skipRead = pos - kSkipRing;
    *out = g_skip[g_skipRead++ & (kSkipRing - 1)];
    return true;
}

Stats Get() {
    Stats s{ (uint32_t)s_fac, (uint32_t)s_req, (uint32_t)s_reqKeyed, (uint32_t)s_reqOther, (uint32_t)s_built,
             (uint32_t)s_builtNoReq, (uint32_t)g_nRows, s_overwrites, s_clears, {}, {} };
    for (int i = 0; i < 6; ++i) s.cls[i] = (uint32_t)s_cls[i];
    for (int i = 0; i < 5; ++i) s.kind[i] = (uint32_t)s_kind[i];
    return s;
}

}  // namespace v2::engine::spawnkey

// engine/spawnlib (spawnlib.h): v1 SpawnLib's NPC path (src/spawn_lib.cpp 100-140 checks, 395-470 notes and dtors,
// 280-304 submit), on v2's thread rule: the submit and every library change run on the game tick; the two dtor detours
// read memory and touch only the in-flight record and a ring.
#include "spawnlib.h"
#include "npc.h"
#include "spawnkey.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/mem.h"

#include <windows.h>
#include <atomic>
#include <cstring>

namespace v2::engine::spawnlib {
namespace {

constexpr uint32_t kSpecVt = 0x01E4A278u, kNpcParamsVt = 0x026FD610u, kCharParamsVt = 0x026FD4F0u, kReqVt = 0x01E6D77Cu;
constexpr int      kLib = 512, kQ = 16, kTried = 256, kSnap = 64;
constexpr uint64_t kGapUs = 1500000, kTimeoutUs = 10000000, kTryWindowUs = 60000000;

struct LibE { uintptr_t spec, specVt, owner, ownerVt, ctx; uint64_t key; uint16_t arch; uint64_t tUs; bool bad; bool fighter; };
LibE g_lib[kLib]; int g_libN = 0;
uint32_t g_subCur = 0, g_builtCur = 0;

struct WantE { uint16_t arch; uint64_t key; uint32_t tag; uint64_t tUs; };
WantE g_q[kQ]; int g_qN = 0;
struct Tried { uint32_t tag; uint64_t t0; int n; };
Tried g_tried[kTried]; int g_triedN = 0;

// The in-flight build. Written by the tick; the dtor detours (any thread) read req/spec and may redirect or clear.
struct Fly { volatile uintptr_t req; volatile uintptr_t spec; uint32_t tag; uint64_t tUs, goneUs; uintptr_t req0, ent; bool active; };   // req0: tick copy
Fly g_fly = {};
uint64_t g_lastFireUs = 0;
struct Done { uint32_t tag; void* ent; };
Done g_done[16]; int g_doneN = 0;

// Live armed NPC specs for the spec-dtor redirect, published by the tick (double buffer).
struct Snap { uintptr_t spec[kSnap]; int n; };
Snap g_snap[2];
std::atomic<int> g_snapIdx{0};
// Specs the engine is destroying (spec dtor, any thread) -> the tick marks their library entries bad.
volatile uintptr_t g_dying[256]; volatile LONG g_dyingPos = 0; LONG g_dyingRead = 0;

volatile LONG s_dying = 0, s_redir = 0, s_redirFail = 0, s_reqGone = 0;
uint32_t s_blobSkipped = 0, s_fallback = 0, s_wants = 0, s_noSpec = 0, s_throttle = 0, s_fired = 0, s_submitFail = 0, s_built = 0, s_timeouts = 0, s_badSpec = 0,
         s_unarmed = 0, s_busy = 0;
bool g_installed = false;
void* g_origSpecDt = nullptr;
void* g_origReqDt = nullptr;
// PlaceNullGuard (S-stealth arm 0 run 1, 2026-11-30: guest 7132 crashed reading null+8 at 0x00637B43 while one of our
// replica builds was in flight). IDA: sub_56AD00(matrix, entity) (cdecl, retn) sets the entity's transform through
// sub_637B40 (mov eax,[ecx+8], ecx = entity) and returns 0 on its own failure path (sub_5220C0 == 0). Its caller there was
// SpawnPositionStaticParams vt[22] sub_6A92E0 (vtable 0x01E5F428, slot 0x01E5F480), whose entity is
// spec->vt[21]() = sub_4F70A0: the spec's current request (spec+0x3C) -> request+0x34 handle -> object, 0 when the slot
// is empty. One spec has one current-request slot, shared by the engine's spawner and our replayed request, so the job can
// meet it empty; S-handover run 6 met the same read through the blob class vt[23] (sub_19DD110, also a caller here).
// UNVERIFIED which interleaving empties it. The guard places nothing for a null entity, as the function's own 0 path does.
void* g_origPlace = nullptr;
volatile LONG s_placeNull = 0;
uint32_t s_fireLines = 0;

bool Readable(uintptr_t p, size_t n) { return p >= 0x10000 && mem::Readable((const void*)p, n); }

// Blob-positioned specs are never replayed: S-handover run 6 (guest 30228) crashed in the manager job placing one
// (0x00637B43 reading null+8, from the blob class's vt[23] sub_19DD110 -> sub_56AD00, params 0x0270FC58 on the stack);
// a blob keeps runtime references (+0xA0 / +0xA8) that its vt[12] sub_19DD020 releases, so a later replay can meet them gone.
constexpr uint32_t kVtPosBlob = 0x0270FC58u;
bool IsBlobSpec(uintptr_t spec) {
    const uintptr_t pos = mem::ReadOr<uintptr_t>(spec + 0x28, 0);
    return pos && mem::ReadOr<uint32_t>(pos, 0) == kVtPosBlob;
}
bool IsNpcSpec(uintptr_t spec) {   // v1 SpecKindRaw for K_NPC
    if (mem::ReadOr<uint32_t>(spec, 0) != kSpecVt || mem::ReadOr<uint16_t>(spec + 0x32, 0) == 0) return false;
    const uintptr_t arr = mem::ReadOr<uintptr_t>(spec + 0x2C, 0);
    const uintptr_t p0 = arr ? mem::ReadOr<uintptr_t>(arr, 0) : 0;
    const uint32_t vt = p0 ? mem::ReadOr<uint32_t>(p0, 0) : 0;
    return vt == kNpcParamsVt || vt == kCharParamsVt;
}
bool SpecValid(const LibE& e) {    // v1 SpecValid
    if (!Readable(e.spec, 0x40) || mem::ReadOr<uint32_t>(e.spec, 0) != e.specVt) return false;
    if (!Readable(e.owner, 4) || mem::ReadOr<uint32_t>(e.owner, 0) != e.ownerVt) return false;
    const uintptr_t arr = mem::ReadOr<uintptr_t>(e.spec + 0x2C, 0);
    if (!Readable(arr, 4)) return false;
    const uintptr_t p0 = mem::ReadOr<uintptr_t>(arr, 0);
    return Readable(p0, 0x50) && IsNpcSpec(e.spec) && !IsBlobSpec(e.spec);
}
bool SpecArmed(uintptr_t spec) {   // v1 SpecArmed: +0x1C's vtable in .rdata, its vt[2] in .text
    const uintptr_t a = mem::ReadOr<uintptr_t>(spec + 0x1C, 0);
    if (!a || !Readable(a, 4)) return false;
    const uintptr_t v = mem::ReadOr<uintptr_t>(a, 0);
    if (v < 0x01E3A000u || v >= 0x0274274Au || !Readable(v, 0x0C)) return false;
    const uintptr_t f = mem::ReadOr<uintptr_t>(v + 8, 0);
    return f >= 0x00401000u && f < 0x01E399F2u;
}
int SpecState(uintptr_t spec) {    // v1 SpecState: -1 idle, -2 the slot is no live request of this spec, else +0x20
    const uintptr_t cur = mem::ReadOr<uintptr_t>(spec + 0x3C, 0);
    if (!cur) return -1;
    if (!Readable(cur, 0x24) || mem::ReadOr<uint32_t>(cur, 0) != kReqVt || mem::ReadOr<uintptr_t>(cur + 0x10, 0) != spec) return -2;
    return (int)mem::ReadOr<uint32_t>(cur + 0x20, 0);
}
bool Usable(int st) { return st == -1 || (st != 1 && st != 2 && st != -2); }   // v1 SpawnLibBusy=1

// ---- detours (any thread) ----------------------------------------------------------------------------------------------
extern "C" void __cdecl SpecDying(uintptr_t spec) {   // sub_501DF0 entry, ecx = spec
    if (!spec) return;
    g_dying[(InterlockedIncrement(&g_dyingPos) - 1) & 255] = spec;
    const uintptr_t req = g_fly.req;
    if (!req || g_fly.spec != spec) return;
    InterlockedIncrement(&s_dying);
    // +0x31: the request owns its spec (request dtor sub_79C640 frees it via sub_A1E800): such a request keeps it.
    if (Readable(req, 0x34) && mem::ReadOr<uint8_t>(req + 0x31, 0)) return;
    const Snap& s = g_snap[g_snapIdx.load(std::memory_order_acquire)];
    for (int i = 0; i < s.n; ++i) {
        const uintptr_t c = s.spec[i];
        if (c == spec || !Readable(c, 0x40) || !IsNpcSpec(c) || !SpecArmed(c)) continue;
        if (Readable(req, 0x14) && mem::ReadOr<uint32_t>(req, 0) == kReqVt &&
            (uintptr_t)InterlockedCompareExchange((volatile LONG*)(req + 0x10), (LONG)c, (LONG)spec) == spec) {
            g_fly.spec = c; InterlockedIncrement(&s_redir); return;
        }
        break;
    }
    InterlockedIncrement(&s_redirFail);
}
extern "C" int __cdecl PlaceGuard(void* matrix, void* ent) {   // sub_56AD00 entry (any thread: the manager job)
    if (!ent) { InterlockedIncrement(&s_placeNull); return 0; }
    return ((int(__cdecl*)(void*, void*))g_origPlace)(matrix, ent);
}
extern "C" void __cdecl ReqDying(uintptr_t req) {     // sub_79C640 entry, ecx = request
    if (req && g_fly.req == req) { g_fly.req = 0; InterlockedIncrement(&s_reqGone); }
}
__declspec(naked) void DetSpecDtor() {
    __asm { pushad
            push ecx
            call SpecDying
            add  esp, 4
            popad
            jmp  dword ptr [g_origSpecDt] }
}
__declspec(naked) void DetReqDtor() {
    __asm { pushad
            push ecx
            call ReqDying
            add  esp, 4
            popad
            jmp  dword ptr [g_origReqDt] }
}

// ---- tick ------------------------------------------------------------------------------------------------------------
LibE* LibFind(uintptr_t spec, uintptr_t owner) {
    for (int i = 0; i < g_libN; ++i) if (g_lib[i].spec == spec && (!owner || g_lib[i].owner == owner)) return &g_lib[i];
    return nullptr;
}

void Learn(uint64_t nowUs) {
    spawnkey::SubmitRec subs[128];
    int n;
    while ((n = spawnkey::ReadSubmits(&g_subCur, subs, 128)) > 0) {
        for (int i = 0; i < n; ++i) {
            const spawnkey::SubmitRec& r = subs[i];
            if (r.ours || !r.spec || !r.owner || !IsNpcSpec(r.spec)) continue;
            if (IsBlobSpec(r.spec)) { ++s_blobSkipped; continue; }
            LibE* e = LibFind(r.spec, r.owner);
            if (!e) {
                int slot = g_libN < kLib ? g_libN++ : 0;
                if (g_libN == kLib && slot == 0) for (int j = 1; j < kLib; ++j) if (g_lib[j].tUs < g_lib[slot].tUs) slot = j;
                e = &g_lib[slot];
                *e = LibE{ r.spec, mem::ReadOr<uint32_t>(r.spec, 0), r.owner, mem::ReadOr<uint32_t>(r.owner, 0), r.ctx, r.key, 0, nowUs, false, false };
            } else {
                e->ctx = r.ctx; e->tUs = nowUs; e->bad = false; if (r.key) e->key = r.key;
                e->specVt = mem::ReadOr<uint32_t>(r.spec, 0); e->ownerVt = mem::ReadOr<uint32_t>(r.owner, 0);
            }
        }
        if (n < 128) break;
    }
    spawnkey::BuiltRec built[128];
    while ((n = spawnkey::ReadBuilt(&g_builtCur, built, 128)) > 0) {
        for (int i = 0; i < n; ++i) {
            const spawnkey::BuiltRec& b = built[i];
            if (g_fly.active && b.req && b.req == g_fly.req0) { g_fly.ent = b.ent; }
            if (!b.spec) continue;
            const uint16_t arch = npc::ArchOf((void*)b.ent);
            if (!arch) continue;
            const uint32_t kr = mem::ReadOr<uint32_t>(b.ent + 0x9C, 0);   // entity +0x9C: kind & 7, role >> 3 & 0x3F (npc.h)
            const bool fighter = ((kr & 7u) == 2 || (kr & 7u) == 3) && npc::IsFighterRole((int)((kr >> 3) & 0x3Fu));
            for (int j = 0; j < g_libN; ++j) if (g_lib[j].spec == b.spec) { g_lib[j].arch = arch; g_lib[j].fighter = fighter; }
        }
        if (n < 128) break;
    }
    for (const LONG pos = g_dyingPos; g_dyingRead < pos; ++g_dyingRead) {
        const uintptr_t sp = g_dying[g_dyingRead & 255];
        for (int j = 0; j < g_libN; ++j) if (g_lib[j].spec == sp) g_lib[j].bad = true;
    }
    // the redirect snapshot: valid armed specs, newest first
    const int next = 1 - g_snapIdx.load(std::memory_order_relaxed);
    Snap& s = g_snap[next];
    s.n = 0;
    for (int j = 0; j < g_libN && s.n < kSnap; ++j) if (!g_lib[j].bad && g_lib[j].arch) s.spec[s.n++] = g_lib[j].spec;
    g_snapIdx.store(next, std::memory_order_release);
}

// pass 0: the class and the spawn-key hint; 1: the class; 2 (S-handover run 5: Havana's blob spawners pick different
// soldier classes per copy, 15 of 20 host wants had no spec of the class): any fighter spec. The replica then looks like
// another soldier at the owner's guard's place, driven by it (visual parity is step 3E).
bool Fits(const LibE& e, int pass, uint16_t arch, uint64_t key) {
    if (e.bad || !e.arch) return false;
    if (pass == 2) return e.fighter;
    if (e.arch != arch) return false;
    return pass == 1 || (key && e.key && (e.key == key || spawnkey::Near(e.key, key)));
}
bool Pick(uint16_t arch, uint64_t key, LibE* out) {
    for (int pass = 0; pass < 3; ++pass) {
        int best = -1;
        for (int j = 0; j < g_libN; ++j) {
            LibE& e = g_lib[j];
            if (!Fits(e, pass, arch, key)) continue;
            if (best < 0 || e.tUs > g_lib[best].tUs) best = j;
        }
        while (best >= 0) {
            LibE& e = g_lib[best];
            if (!SpecValid(e)) { e.bad = true; ++s_badSpec; }
            else if (!SpecArmed(e.spec)) ++s_unarmed;
            else if (!Usable(SpecState(e.spec))) ++s_busy;
            else { *out = e; if (pass == 2) ++s_fallback; return true; }
            // next newest of this pass
            const uint64_t lim = e.tUs; int nb = -1;
            for (int j = 0; j < g_libN; ++j) {
                LibE& c = g_lib[j];
                if (c.tUs >= lim || !Fits(c, pass, arch, key)) continue;
                if (nb < 0 || c.tUs > g_lib[nb].tUs) nb = j;
            }
            best = nb;
        }
    }
    return false;
}

bool TryAllowed(uint32_t tag, uint64_t nowUs) {   // v1: at most 2 tries per id per 60 s
    for (int i = 0; i < g_triedN; ++i) {
        Tried& t = g_tried[i];
        if (t.tag != tag) continue;
        if (nowUs - t.t0 > kTryWindowUs) { t.t0 = nowUs; t.n = 0; }
        if (t.n >= 2) return false;
        ++t.n; return true;
    }
    Tried& t = g_tried[g_triedN < kTried ? g_triedN++ : (int)(nowUs % kTried)];
    t = Tried{ tag, nowUs, 1 };
    return true;
}

uint64_t g_nowUs = 0;

}  // namespace

bool Install() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kSpecDt[6] = { 0x55, 0x8B, 0xEC, 0x51, 0x53, 0x56 };         // push ebp; mov ebp,esp; push ecx; push ebx; push esi
    static const uint8_t kReqDt[7] = { 0x55, 0x8B, 0xEC, 0x51, 0x56, 0x8B, 0xF1 };     // push ebp; mov ebp,esp; push ecx; push esi; mov esi,ecx
    const bool a = spawnkey::Installed() &&
                   hooks::FunctionHook("spawnlib", "SpawningSpecificationDtor", 0x00501DF0, kSpecDt, sizeof(kSpecDt), (void*)&DetSpecDtor, &g_origSpecDt);
    const bool b = a && hooks::FunctionHook("spawnlib", "SpawningRequestDtor", 0x0079C640, kReqDt, sizeof(kReqDt), (void*)&DetReqDtor, &g_origReqDt);
    static const uint8_t kPlace[7] = { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x0C };   // push ebp; mov ebp,esp; push esi; mov esi,[ebp+0Ch]
    const bool c = b && hooks::FunctionHook("spawnlib", "PlaceNullGuard", 0x0056AD00, kPlace, sizeof(kPlace), (void*)&PlaceGuard, &g_origPlace);
    g_installed = a && b && c;
    s_done = g_installed ? 1 : 0;
    return g_installed;
}

bool Installed() { return g_installed; }

void Tick(uint64_t nowUs) {
    if (!g_installed) return;
    g_nowUs = nowUs;
    Learn(nowUs);
    if (g_fly.active) {
        if (g_fly.ent) {
            if (g_doneN < 16) g_done[g_doneN++] = Done{ g_fly.tag, (void*)g_fly.ent };
            ++s_built; g_fly.active = false; g_fly.req = 0;
        } else if (nowUs - g_fly.tUs > kTimeoutUs) {
            ++s_timeouts; g_fly.active = false; g_fly.req = 0;
        } else if (!g_fly.req) {   // the request ended: its built record may still be in the ring, so give it 1 s
            if (!g_fly.goneUs) g_fly.goneUs = nowUs;
            else if (nowUs - g_fly.goneUs > 1000000) { ++s_timeouts; g_fly.active = false; }
        }
    }
    if (g_fly.active || !g_qN || nowUs - g_lastFireUs < kGapUs) return;
    const WantE w = g_q[0];
    memmove(g_q, g_q + 1, sizeof(WantE) * (size_t)(--g_qN));
    LibE e;
    if (!Pick(w.arch, w.key, &e)) { ++s_noSpec; return; }
    g_lastFireUs = nowUs;
    spawnkey::SetOurSubmit(true);
    const char ok = ((char(__cdecl*)(uintptr_t, uintptr_t, uintptr_t, uint32_t, uint32_t))0x00569560)(e.spec, e.owner, e.ctx, 0, 0);
    spawnkey::SetOurSubmit(false);
    const uintptr_t req = spawnkey::TakeOurRequest();
    ++s_fired;
    if (s_fireLines < 400) {   // which spec each replay uses (the 0x00637B43 crash: name its spec next time)
        ++s_fireLines;
        const uintptr_t pos = mem::ReadOr<uintptr_t>(e.spec + 0x28, 0);
        LOGI("[Spawn] fire tag %08X spec %08X posVt %08X arch %04X key %016llX ok %d req %08X\n", w.tag, (uint32_t)e.spec,
             pos ? mem::ReadOr<uint32_t>(pos, 0) : 0u, (unsigned)e.arch, (unsigned long long)e.key, ok ? 1 : 0, (uint32_t)req);
    }
    if (!ok || !req) { ++s_submitFail; return; }
    g_fly.spec = e.spec; g_fly.tag = w.tag; g_fly.tUs = nowUs; g_fly.goneUs = 0; g_fly.req0 = req; g_fly.ent = 0; g_fly.active = true; g_fly.req = req;
}

bool Want(uint16_t arch, uint64_t key, uint32_t tag) {
    if (!g_installed || !arch || !tag) return false;
    if (Pending(tag)) return true;
    bool known = false;
    for (int j = 0; j < g_libN; ++j) if (!g_lib[j].bad && (g_lib[j].arch == arch || g_lib[j].fighter)) { known = true; break; }
    if (!known) { ++s_noSpec; return false; }
    if (g_qN >= kQ || !TryAllowed(tag, g_nowUs)) { ++s_throttle; return false; }
    g_q[g_qN++] = WantE{ arch, key, tag, g_nowUs };
    ++s_wants;
    return true;
}

bool Pending(uint32_t tag) {
    if (g_fly.active && g_fly.tag == tag) return true;
    for (int i = 0; i < g_qN; ++i) if (g_q[i].tag == tag) return true;
    return false;
}

bool TakeBuilt(uint32_t* tag, void** ent) {
    if (!g_doneN) return false;
    *tag = g_done[0].tag; *ent = g_done[0].ent;
    memmove(g_done, g_done + 1, sizeof(Done) * (size_t)(--g_doneN));
    return true;
}

Stats Get() {
    int withArch = 0; for (int j = 0; j < g_libN; ++j) if (!g_lib[j].bad && g_lib[j].arch) ++withArch;
    return Stats{ (uint32_t)g_libN, (uint32_t)withArch, s_wants, s_noSpec, s_throttle, s_fired, s_submitFail, s_built, s_timeouts,
                  s_badSpec, s_unarmed, s_busy, (uint32_t)s_dying, (uint32_t)s_redir, (uint32_t)s_redirFail, (uint32_t)s_reqGone, s_fallback, s_blobSkipped,
                  (uint32_t)s_placeNull };
}

}  // namespace v2::engine::spawnlib

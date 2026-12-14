// engine/spawnlib (spawnlib.h): v1 SpawnLib's NPC path (src/spawn_lib.cpp 100-140 checks, 395-470 notes and dtors,
// 280-304 submit), on v2's thread rule: the submit and every library change run on the game tick; the two dtor detours
// read memory and touch only the in-flight record and a ring.
#include "spawnlib.h"
#include "npc.h"
#include "ship.h"
#include "shiplook.h"
#include "spawnkey.h"
#include "world.h"
#include "scimitar/DuplicationManager.h"
#include "../core/config.h"
#include "../core/dbuf.h"
#include "../core/crash_ctx.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../core/spsc.h"

#include <windows.h>
#include <atomic>
#include <cstring>

namespace v2::engine::spawnlib {
namespace {

constexpr uint32_t kSpecVt = 0x01E4A278u, kNpcParamsVt = 0x026FD610u, kCharParamsVt = 0x026FD4F0u, kReqVt = 0x01E6D77Cu;
constexpr int      kLib = 512, kQ = 16, kTried = 256, kSnap = 64;
constexpr uint64_t kGapUs = 1500000, kTimeoutUs = 10000000, kTryWindowUs = 60000000;

struct LibE { uintptr_t spec, specVt, owner, ownerVt, ctx; uint64_t key; uint16_t arch; uint64_t tUs; bool bad; bool fighter; int8_t ftype; };   // ftype: npc::FighterType of its last body (-1 unknown)
LibE g_lib[kLib]; int g_libN = 0;
uint32_t g_subCur = 0, g_builtCur = 0;

struct WantE { uint16_t arch; uint64_t key; uint32_t tag; uint64_t tUs; int8_t ftype; };   // ftype >= 2: the type gate (bug 4)
WantE g_q[kQ]; int g_qN = 0;
struct Tried { uint32_t tag; uint64_t t0; int n; };
Tried g_tried[kTried]; int g_triedN = 0;

// The in-flight build. Written by the tick; the dtor detours (any thread) read req/spec and may redirect or clear.
struct Fly { volatile uintptr_t req; volatile uintptr_t spec; uint32_t tag, gen; uint64_t tUs, goneUs; uintptr_t req0, ent; bool active; };   // req0: tick copy; gen: WorldGen at fire
Fly g_fly = {};
uint64_t g_lastFireUs = 0;
struct Done { uint32_t tag, gen; void* ent; };   // gen: the world the body was built in
Done g_done[16]; int g_doneN = 0;

// Live armed NPC specs for the spec-dtor redirect, published by the tick (double buffer).
struct Snap { uintptr_t spec[kSnap]; int n; };
DoubleBuf<Snap> g_snap;
// Specs the engine is destroying (spec dtor, any thread) -> the tick marks their library entries bad.
volatile uintptr_t g_dying[256]; volatile LONG g_dyingPos = 0; LONG g_dyingRead = 0;

volatile LONG s_dying = 0, s_redir = 0, s_redirFail = 0, s_reqGone = 0;
uint32_t s_blobSkipped = 0, s_fallback = 0, s_wants = 0, s_noSpec = 0, s_throttle = 0, s_tryCap = 0, s_fired = 0, s_submitFail = 0, s_built = 0, s_timeouts = 0, s_badSpec = 0,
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

// ---- ships (spawnlib.h "ship replay"; v1 src/spawn_lib.cpp 144-305 private owner + borrow + submit, 420-480 build /
// spec-dtor / request-dtor notes, 588-597 upkeep; src/ship_spawn_replay.cpp queue, class gate, give-up) --------------------
constexpr uint32_t kShipParamsVt = 0x0270A538u, kOwnerNavalVt = 0x02708E80u;
constexpr int      kShipLib = 128, kInf = 256, kBw = 32, kShipQ = 32, kShipDone = 16, kShipSnap = 32;
constexpr uint64_t kShipGapUs = 2000000, kShipTimeoutUs = 10000000, kBorrowEarlyUs = 3000000, kInfDeadUs = 15000000;

bool IsShipSpec(uintptr_t spec) {
    if (mem::ReadOr<uint32_t>(spec, 0) != kSpecVt || mem::ReadOr<uint16_t>(spec + 0x32, 0) == 0) return false;
    const uintptr_t arr = mem::ReadOr<uintptr_t>(spec + 0x2C, 0);
    const uintptr_t p0 = arr ? mem::ReadOr<uintptr_t>(arr, 0) : 0;
    return p0 && mem::ReadOr<uint32_t>(p0, 0) == kShipParamsVt;   // AI ships only (never SpawnPlayerShipParams 0x026A20C8)
}
bool Replayable(uint32_t cls) { return cls != 0 && cls != 7 && !(cls >= 8 && cls <= 16) && cls < 64; }   // v1 design s7 step 2

struct ShipLibE { uintptr_t spec, specVt, owner, ownerVt, ctx; uint32_t cls; uint64_t tUs; bool bad; bool haveSpawn; float spawn[3]; };
// S-sea-ai run 14: a replay hull waits 2 s at its spawn point before it is driven (runs 9/11 crash guard), and a spawn point
// 900-1000 m from the guest showed it there as a guest-only ship (A3). Each spec's spawn point is learned from its builds;
// specs that spawn farther than the avoid radius from the guest go first.
float g_avoid[3] = {}; float g_avoidR2 = 0; bool g_haveAvoid = false;
uint32_t s_sNearSpawn = 0, s_sCloneFail = 0, s_sLookSet = 0, s_sLookMiss = 0;
bool g_ownedRedirect = false;   // [Coop] OwnedSpecRedirect, set at Install
ShipLibE g_shipLib[kShipLib]; int g_shipLibN = 0;
bool ShipSpecValid(const ShipLibE& e) {
    if (!Readable(e.spec, 0x40) || mem::ReadOr<uint32_t>(e.spec, 0) != e.specVt) return false;
    if (!Readable(e.owner, 4) || mem::ReadOr<uint32_t>(e.owner, 0) != e.ownerVt || e.ownerVt != kOwnerNavalVt) return false;
    const uintptr_t arr = mem::ReadOr<uintptr_t>(e.spec + 0x2C, 0);
    return Readable(arr, 4) && Readable(mem::ReadOr<uintptr_t>(arr, 0), 0x50) && IsShipSpec(e.spec);
}

// Live armed ship specs for the spec-dtor redirect, published by the tick (double buffer).
struct ShipSnap { uintptr_t spec[kShipSnap]; uint32_t cls[kShipSnap]; int n; };
DoubleBuf<ShipSnap> g_shipSnap;

volatile LONG s_ownerSwap = 0, s_ownerSwapMiss = 0, s_lateRestore = 0, s_bwRestored = 0, s_bwKept = 0, s_sRedir = 0, s_sRedirFail = 0,
              s_sRedirOwned = 0, s_sReqDtor = 0, s_fo[24] = {};
uint32_t g_shipGen = 0; uint64_t g_shipGenUs = 0; uint32_t s_sSettleDrop = 0, s_sSettleHeld = 0;

// [Coop] PeerShip: a reserve source spec for the partner's Jackdaw. S-sea-soak run 2: after a travel the host had no live
// AI ship spec for 90+ s (the lib's specs die with their requests), so no ghost. One private deep clone (sub_4FECD0 in a
// duplication scope, as the fire path makes) of a live lib spec per world, never registered or submitted: no request owns
// it, so it outlives the traffic it came from. The Jackdaw build clones from it only when no live spec is valid; it is
// checked with ShipSpecValid each time (its owner is the world's naval manager: a reload ends it). One clone is left per
// world reload (not freed: no engine release path known for an unregistered spec). UNVERIFIED live.
ShipLibE g_reserve{}; bool g_haveReserve = false; uint32_t g_reserveGen = 0, s_sReserve = 0, s_sReserveUsed = 0;
// [Coop] ShipReserveWorld: the naval manager of a World (pure reads). sub_1977C10(world), a per-World init callback
// (sub_F72C70), builds one (ctor sub_1977A60: vt 0x02708F04, +8 the owner interface vt 0x02708E80, +0x30 the container,
// +0xA8 = the World) and appends it to the array *0x04E24D70 (count u16 0x04E24D76); sub_195EF60(world) removes and frees
// it with the World. sub_194AFB0 is the engine's lookup. A spec whose owner is mgr + 8 lives with that World, and our
// submit's ctx (sub_569560 a3 -> dword_2AC1E88 vt+132) is the World, as the manager's own spawner passes *(mgr+0xA8).
constexpr uint32_t kNavalMgrVt = 0x02708F04u;
uintptr_t NavalManagerOf(uintptr_t world) {
    if (!world) return 0;
    const uintptr_t arr = mem::ReadOr<uintptr_t>(0x04E24D70u, 0);
    const uint32_t n = mem::ReadOr<uint16_t>(0x04E24D76u, 0);
    if (!arr || n > 64) return 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uintptr_t m = mem::ReadOr<uintptr_t>(arr + 4 * i, 0);
        if (m && mem::ReadOr<uint32_t>(m, 0) == kNavalMgrVt && mem::ReadOr<uintptr_t>(m + 0xA8, 0) == world) return m;
    }
    return 0;
}
uintptr_t CurrentNavalOwner() { const uintptr_t m = NavalManagerOf((uintptr_t)CurrentWorld()); return m ? m + 8 : 0; }
// S-reserve run 1: a fast travel at sea passes through the loading World (its own manager) while the sea World's manager
// stays in the array ("of 2"), and the travel returns to the same World and manager; a change of World (Havana -> sea)
// leaves one ("of 1"). So the reserve is kept while its manager is listed, and used while that is the current World's.
bool ManagerListed(uintptr_t mgr) {
    const uintptr_t arr = mem::ReadOr<uintptr_t>(0x04E24D70u, 0);
    const uint32_t n = mem::ReadOr<uint16_t>(0x04E24D76u, 0);
    if (!mgr || !arr || n > 64) return false;
    for (uint32_t i = 0; i < n; ++i) if (mem::ReadOr<uintptr_t>(arr + 4 * i, 0) == mgr) return mem::ReadOr<uint32_t>(mgr, 0) == kNavalMgrVt;
    return false;
}
bool ReserveKept() { return g_haveReserve && g_reserve.owner && ManagerListed(g_reserve.owner - 8) && ShipSpecValid(g_reserve); }
bool ReserveOk() {   // usable for a build now
    if (!g_haveReserve) return false;
    if (Cfg().shipReserveWorld) { if (!g_reserve.owner || g_reserve.owner != CurrentNavalOwner()) return false; }
    else if (g_reserveGen != tick::WorldGen()) return false;
    return ShipSpecValid(g_reserve);
}
uint32_t g_reserveSeenGen = 0;
void KeepReserve() {
    if (Cfg().shipReserveWorld && g_reserveSeenGen != tick::WorldGen()) {   // evidence for ShipReserveWorld (own line)
        g_reserveSeenGen = tick::WorldGen();
        const uintptr_t w = (uintptr_t)CurrentWorld(), m = NavalManagerOf(w);
        LOGI("[Spawn] world gen %u: world %08X naval manager %08X (of %u), reserve %08X owner %08X listed %d usable %d\n", g_reserveSeenGen,
             (uint32_t)w, (uint32_t)m, (uint32_t)mem::ReadOr<uint16_t>(0x04E24D76u, 0), g_haveReserve ? (uint32_t)g_reserve.spec : 0u,
             g_haveReserve ? (uint32_t)g_reserve.owner : 0u, ReserveKept() ? 1 : 0, ReserveOk() ? 1 : 0);
    }
    if (ReserveOk()) return;
    if (Cfg().shipReserveWorld && ReserveKept() && !CurrentNavalOwner()) return;   // between Worlds: keep it
    const bool keepOld = Cfg().shipReserveWorld && ReserveKept();   // another live World's: replaced only by a clone of ours
    if (!keepOld) g_haveReserve = false;
    if (mem::ReadOr<uintptr_t>(kSpecVt + 0x0C, 0) != 0x004FECD0u) return;
    const uintptr_t curOwner = Cfg().shipReserveWorld ? CurrentNavalOwner() : 0;
    if (Cfg().shipReserveWorld && !curOwner) return;   // no naval manager for the current World (yet)
    for (int j = 0; j < g_shipLibN; ++j) {
        const ShipLibE& e = g_shipLib[j];
        if (e.bad || !ShipSpecValid(e) || mem::ReadOr<uint32_t>(e.spec, 0) != kSpecVt) continue;
        if (curOwner && e.owner != curOwner) continue;   // a spec of a World that is going away
        DuplicationManager::Begin(0, 1);
        const uintptr_t c = ((uintptr_t(__thiscall*)(uintptr_t, uint32_t, uint32_t))0x004FECD0)(e.spec, 0, 0);
        DuplicationManager::End();
        if (!c || !Readable(c, 0x60) || mem::ReadOr<uint32_t>(c, 0) != kSpecVt || !IsShipSpec(c)) return;
        g_reserve = e; g_reserve.spec = c; g_reserve.specVt = kSpecVt; g_reserve.bad = false;
        if (curOwner) g_reserve.ctx = (uintptr_t)CurrentWorld();
        g_haveReserve = true; g_reserveGen = tick::WorldGen(); ++s_sReserve;
        LOGI("[Spawn] jackdaw reserve spec %08X cloned from %08X (class %u, world gen %u)\n", (uint32_t)c, (uint32_t)e.spec, e.cls, g_reserveGen);
        return;
    }
}
uint32_t s_sWants = 0, s_sNoSpec = 0, s_sThrottle = 0, s_sGaveUp = 0, s_sFired = 0, s_sSubmitFail = 0, s_sBuilt = 0, s_sClassMiss = 0,
         s_sTimeouts = 0, s_sBadSpec = 0, s_sUnarmed = 0, s_sBusy = 0, s_bwEarly = 0, s_infDead = 0, s_sDeclSlot = 0, s_sBusySt[4] = {};

// Slot borrow: our submit makes our request the spec's current one (+0x3C). The old one goes back at our build's adoption
// callback (late restore) if it is still a live built request of the spec (vt, +0x10 == spec, +0x20 == 4).
// A request we declined (state 1, inert) also goes back: S-sea-ai run 9 (2026-11-30) kept our built request in such a slot
// and the guest crashed 0.5 s after that first build (write fault 0x0134E162: sub_134E130, a graph handler registered as
// 0x2764E875 in sub_1373210, writes the entity's ActionComponent (class info 0x02786A08) +0x34 with no null check).
// UNVERIFIED that the kept slot caused it; restoring leaves the spec exactly as the engine's requester last saw it.
struct Borrow { volatile uintptr_t req; uintptr_t spec, old; uint64_t tUs; bool oldDeclined; };
Borrow g_bw[kBw];
volatile LONG s_bwRestoredDecl = 0;
void BorrowRestore(uintptr_t req) {   // any thread (adoption callback on the job, or the tick's 3 s fallback)
    if (!req) return;
    for (Borrow& b : g_bw) {
        if (b.req != req || (uintptr_t)InterlockedCompareExchange((volatile LONG*)&b.req, 0, (LONG)req) != req) continue;
        const uintptr_t o = b.old, s = b.spec;
        const uint32_t st = (o && Readable(o, 0x24)) ? mem::ReadOr<uint32_t>(o + 0x20, 0) : 0;
        if (o && Readable(o, 0x24) && mem::ReadOr<uint32_t>(o, 0) == kReqVt && mem::ReadOr<uintptr_t>(o + 0x10, 0) == s &&
            (st == 4 || (b.oldDeclined && st == 1)) && Readable(s, 0x40) &&
            (uintptr_t)InterlockedCompareExchange((volatile LONG*)(s + 0x3C), (LONG)o, (LONG)req) == req) {
            InterlockedIncrement(st == 4 ? &s_bwRestored : &s_bwRestoredDecl);
        } else InterlockedIncrement(&s_bwKept);
        return;
    }
}

// The private owner (v1 PrivateOwnerFor). Slot conventions from IDA (v1 :149-153): [4]-[8] [10] [11] thiscall 2 args
// retn 8 ([4] sub_5C58E0 0x5C59BE and [10] sub_5C5FC0 0x5C60DA push (request, entity): the adoption calls); [17] the
// deleting-dtor thunk (char) retn 4; [19] no args, plain retn. Every other slot is the engine's own and ignores this.
uintptr_t __fastcall FoS4(uintptr_t, uintptr_t, uintptr_t req, uintptr_t) { InterlockedIncrement(&s_fo[4]); BorrowRestore(req); InterlockedIncrement(&s_lateRestore); return 0; }
uintptr_t __fastcall FoS10(uintptr_t, uintptr_t, uintptr_t req, uintptr_t) { InterlockedIncrement(&s_fo[10]); BorrowRestore(req); InterlockedIncrement(&s_lateRestore); return 0; }
#define FO_STUB2(i) uintptr_t __fastcall FoS##i(uintptr_t, uintptr_t, uintptr_t, uintptr_t) { InterlockedIncrement(&s_fo[i]); return 0; }
FO_STUB2(5) FO_STUB2(6) FO_STUB2(7) FO_STUB2(8) FO_STUB2(11)
#undef FO_STUB2
uintptr_t __fastcall FoS17(uintptr_t self, uintptr_t, uint32_t) { InterlockedIncrement(&s_fo[17]); return self; }
uint8_t __fastcall FoS19(uintptr_t, uintptr_t) { InterlockedIncrement(&s_fo[19]); return 1; }   // built requests go back to the client
uintptr_t g_foVt[24] = {};
alignas(16) uint8_t g_foObj[0x400] = {};   // zeroed, lives forever (built ships keep the owner pointer); interface = +8
uintptr_t PrivateOwner() {   // game tick
    if (!g_foVt[0]) {
        if (!mem::Read((const void*)(uintptr_t)kOwnerNavalVt, g_foVt, sizeof(g_foVt))) { memset(g_foVt, 0, sizeof(g_foVt)); return 0; }
        g_foVt[4] = (uintptr_t)&FoS4; g_foVt[5] = (uintptr_t)&FoS5; g_foVt[6] = (uintptr_t)&FoS6; g_foVt[7] = (uintptr_t)&FoS7;
        g_foVt[8] = (uintptr_t)&FoS8; g_foVt[10] = (uintptr_t)&FoS10; g_foVt[11] = (uintptr_t)&FoS11; g_foVt[17] = (uintptr_t)&FoS17;
        g_foVt[19] = (uintptr_t)&FoS19;
        for (int i = 0; i < 3; ++i) *(uintptr_t*)(g_foObj + 4 * i) = (uintptr_t)g_foVt;
    }
    return (uintptr_t)(g_foObj + 8);
}

// Our ship requests, queued and built, until their request dtor (no expiry: v1 T7 AV 0x69D0A5 after an expired entry).
struct Inf { volatile uintptr_t req; volatile uintptr_t spec; uint32_t cls; uint64_t tUs; uintptr_t realOwner; volatile LONG built; };
Inf g_inf[kInf];
volatile LONG g_infLock = 0;
struct InfGuard { InfGuard() { while (InterlockedCompareExchange(&g_infLock, 1, 0) != 0) YieldProcessor(); } ~InfGuard() { InterlockedExchange(&g_infLock, 0); } };

// Set around our ship submit on the game thread; the factory observer (same thread, inside the submit) consumes them.
struct PendShip { bool on; uintptr_t spec, old, real; uint32_t cls; uint64_t tUs; bool oldDeclined; };
PendShip g_pendShip = {};
// Our ship build in flight (tick), the request dtor clears req.
struct ShipFly { volatile uintptr_t req; uintptr_t req0, spec, src, ent; uint32_t tag, cls, gen; uint64_t tUs, goneUs; bool active; bool jack; };   // spec: our clone of src; gen: WorldGen at fire
ShipFly g_sfly = {};
struct ShipWant { uint32_t cls, tag; uint64_t tUs; bool jack; bool hasLook; shipwire::Look look; };   // look: [Coop] ShipLook
uintptr_t g_jackEnt = 0; uint32_t g_jackTag = 0, g_jackGen = 0;
// [Coop] PeerShipLook: the selector provider, the clone spec of the Jackdaw build in flight (set on the tick before its
// submit, read by OnBuiltJob on the job thread) and that build's read-back (written by the job, published by the tick).
JackLookFn g_jackLook = nullptr;
volatile uintptr_t g_jackSpec = 0;
volatile LONG g_jackRbReady = 0;
int g_jackRbN = -1; uint32_t g_jackRbKeys[shiplook::kMaxKeys] = {};
bool g_jackSelSet = false; uint32_t g_jackSetHash = 0;
JackReadback g_jackRb;
ShipWant g_sq[kShipQ]; int g_sqN = 0;
struct ShipDone { uint32_t tag, cls, gen; void* ent; };
ShipDone g_sdone[kShipDone]; int g_sdoneN = 0;
struct Fail { uint64_t t0; int n; };
Fail g_sfail[64];
// Builds and finished records of an older world (tick::WorldGen moved on): dropped, never handed out (the body is gone).
uint32_t s_staleFly = 0, s_staleDone = 0;
// A world change: every in-flight build and every finished record not yet taken belongs to the old world.
void DropStale(uint32_t gen) {
    if (g_fly.active && g_fly.gen != gen) { ++s_staleFly; g_fly.active = false; g_fly.req = 0; g_fly.ent = 0; }
    if (g_sfly.active && g_sfly.gen != gen) { ++s_staleFly; g_sfly.active = false; g_sfly.req = 0; g_sfly.ent = 0; }
    int k = 0; for (int i = 0; i < g_doneN; ++i) { if (g_done[i].gen == gen) g_done[k++] = g_done[i]; else ++s_staleDone; } g_doneN = k;
    k = 0; for (int i = 0; i < g_sdoneN; ++i) { if (g_sdone[i].gen == gen) g_sdone[k++] = g_sdone[i]; else ++s_staleDone; } g_sdoneN = k;
    if (g_jackEnt && g_jackGen != gen) { ++s_staleDone; g_jackEnt = 0; g_jackTag = 0; }
}
uint64_t g_lastShipFireUs = 0, g_lastShipMaintUs = 0;
void NoteShipFail(uint32_t cls, uint64_t nowUs) {   // v1 NoteFail / GaveUp: 3 failures of a class in 60 s -> skip it
    if (cls >= 64) return;
    Fail& f = g_sfail[cls];
    if (nowUs - f.t0 > 60000000) { f.t0 = nowUs; f.n = 0; }
    ++f.n;
}
bool ShipGaveUp(uint32_t cls, uint64_t nowUs) { return cls < 64 && g_sfail[cls].n >= 3 && nowUs - g_sfail[cls].t0 <= 60000000; }

void OnOurRequest(uintptr_t req) {   // spawnkey factory detour, our submitting thread
    if (!g_pendShip.on || !req) return;
    g_pendShip.on = false;
    if (g_pendShip.old) for (Borrow& b : g_bw) if (!b.req) { b.spec = g_pendShip.spec; b.old = g_pendShip.old; b.tUs = g_pendShip.tUs; b.oldDeclined = g_pendShip.oldDeclined; MemoryBarrier(); b.req = req; break; }
    InfGuard gd;
    for (Inf& f : g_inf) if (!f.req) { f.spec = g_pendShip.spec; f.cls = g_pendShip.cls; f.tUs = g_pendShip.tUs; f.realOwner = g_pendShip.real; f.built = 0; MemoryBarrier(); f.req = req; return; }
}
// SpawningParams build sub_46D8E0 (thiscall(params, int), retn 4; IDA 2026-12-06): builds from +0x4C with the RowSelector
// at +0x3C, then, unless +0x94 & 1, clears it (sub_469D10 at 0x0046D948). Its entry is the last place the selector the
// ghost is built with can be read. Manager job thread under the engine's lock: memory reads only.
using BuildParamsFn = int(__thiscall*)(void*, int);
BuildParamsFn g_origBuildParams = nullptr;
// [Coop] ShipLook: every AI ship build's template and row selection, read here (before the build clears +0x3C) and paired
// with the entity sub_46D8E0 returns (sub_1996AB0 takes it as the built ship: sub_468830, sub_5001A0 on it). Job thread
// under the engine's spawning lock (one producer at a time): memory reads and one ring push.
std::atomic<int> g_lookCap{0};
Spsc<BuiltLook, 64> g_looks;
std::atomic<uint32_t> s_lookCaptured{0}, s_lookDropped{0};
uint64_t HandleId(uintptr_t hc) {   // a handle container's object id (+0xC / +0x10, sub_1B0AC30; spec-loading.md F6)
    if (!hc || !mem::Readable((const void*)hc, 0x14)) return 0;
    return ((uint64_t)mem::ReadOr<uint32_t>(hc + 0x10, 0) << 32) | mem::ReadOr<uint32_t>(hc + 0xC, 0);
}
int __fastcall DetBuildParams(void* params, void*, int a2) {
    BuiltLook bl; bool cap = false;
    if (g_lookCap.load(std::memory_order_relaxed) && mem::ReadOr<uint32_t>((uintptr_t)params, 0) == kShipParamsVt) {
        const uintptr_t p = (uintptr_t)params;
        bl.tplId = HandleId(mem::ReadOr<uintptr_t>(p + 0x88, 0));   // the template step's pick (sub_46D6F0 0x0046D7BD / 0x0046D858)
        bl.selId = HandleId(mem::ReadOr<uintptr_t>(p + 0x4C, 0));   // the builder this call builds from (0x0046D8E9)
        bl.n = shiplook::SelectorKeys(p + 0x3C, bl.keys, shipwire::kMaxKeys);
        bl.c8 = mem::ReadOr<uint16_t>(p + 0x3C + 0x0E, 0xFFFF); bl.c14 = mem::ReadOr<uint16_t>(p + 0x3C + 0x1A, 0xFFFF);
        cap = true;
    }
    const uintptr_t spec = g_jackSpec;
    if (spec) {
        const uintptr_t arr = mem::ReadOr<uintptr_t>(spec + 0x2C, 0);
        const uintptr_t p = arr ? mem::ReadOr<uintptr_t>(arr, 0) : 0;
        if (p && p == (uintptr_t)params) {
            g_jackRbN = shiplook::SelectorKeys(p + 0x3C, g_jackRbKeys, shiplook::kMaxKeys);
        }
    }
    const int ent = g_origBuildParams(params, a2);
    if (cap && ent) {
        bl.ent = (void*)(uintptr_t)ent;
        if (g_looks.Push(bl)) s_lookCaptured.fetch_add(1, std::memory_order_relaxed);
        else s_lookDropped.fetch_add(1, std::memory_order_relaxed);
    }
    return ent;
}
void OnBuiltJob(uintptr_t req, uintptr_t) {   // spawnkey DetSet entry, manager job thread, before the owner callbacks
    InfGuard gd;
    for (Inf& f : g_inf) {
        if (f.req != req) continue;
        if (f.spec && f.spec == g_jackSpec) {   // [Coop] PeerShipLook read-back: published here, read at the build's entry
            // (DetBuildParams): by now sub_46D8E0 has emptied the selector (sub_469D10 -> sub_7A4350 -> sub_415E80, IDA
            // 2026-12-06), which is why every read here gave 0 keys (S-appearance run 1)
            InterlockedExchange(&g_jackRbReady, 1);
        }
        const uintptr_t po = (uintptr_t)(g_foObj + 8);
        if ((uintptr_t)InterlockedCompareExchange((volatile LONG*)(req + 0x0C), (LONG)po, (LONG)f.realOwner) == f.realOwner) InterlockedIncrement(&s_ownerSwap);
        else InterlockedIncrement(&s_ownerSwapMiss);
        f.built = 1;
        return;
    }
}
void ShipSpecDying(uintptr_t spec) {   // spec dtor, any thread
    InfGuard gd;   // vs the request dtor: never write into a request being destroyed
    for (Inf& f : g_inf) {
        const uintptr_t req = f.req;
        if (!req || f.spec != spec) continue;
        for (Borrow& b : g_bw) if (b.req == req) b.req = 0;   // nothing is ever written into the freed spec
        // Owns its spec (our ship clones, req+0x31 = 1). The request's own dtor frees it after ReqDying took the entry out
        // (so that path never reaches here); reaching here, the clone died under the live request: S-capture run 2
        // (2026-12-07, host) crashed on it, the released-list walk sub_F8F260 (sub_4EFD00(spec) = +0x24, cleared by
        // sub_501DF0) and the request dtor (spec+0x3C == req -> sub_4EDF60 -> vt[16] of the freed spec). [Coop]
        // OwnedSpecRedirect: re-point it like a borrowed one and clear +0x31, so the dtor never frees the substitute.
        const bool owned = Readable(req, 0x34) && mem::ReadOr<uint8_t>(req + 0x31, 0);
        if (owned) { InterlockedIncrement(&s_sRedirOwned); if (!g_ownedRedirect) continue; }
        uintptr_t sub = 0;
        {
            DoubleBuf<ShipSnap>::Reader s(g_shipSnap);
            for (int pass = 0; pass < 2 && !sub; ++pass)
                for (int i = 0; i < s->n; ++i) {
                    const uintptr_t c = s->spec[i];
                    if (c == spec || (pass == 0 && (!f.cls || s->cls[i] != f.cls))) continue;
                    if (Readable(c, 0x40) && IsShipSpec(c) && SpecArmed(c)) { sub = c; break; }
                }
        }
        if (sub && Readable(req, 0x14) && mem::ReadOr<uint32_t>(req, 0) == kReqVt &&
            (uintptr_t)InterlockedCompareExchange((volatile LONG*)(req + 0x10), (LONG)sub, (LONG)spec) == spec) {
            if (owned) *(volatile uint8_t*)(req + 0x31) = 0;   // the substitute is the engine's: never freed by our request
            f.spec = sub; InterlockedIncrement(&s_sRedir);
        }
        else InterlockedIncrement(&s_sRedirFail);
    }
}

// ---- detours (any thread) ----------------------------------------------------------------------------------------------
extern "C" void __cdecl SpecDying(uintptr_t spec) {   // sub_501DF0 entry, ecx = spec
    if (!spec) return;
    g_dying[(InterlockedIncrement(&g_dyingPos) - 1) & 255] = spec;
    ShipSpecDying(spec);
    const uintptr_t req = g_fly.req;
    if (!req || g_fly.spec != spec) return;
    InterlockedIncrement(&s_dying);
    // +0x31: the request owns its spec (request dtor sub_79C640 frees it via sub_A1E800): such a request keeps it.
    if (Readable(req, 0x34) && mem::ReadOr<uint8_t>(req + 0x31, 0)) return;
    DoubleBuf<Snap>::Reader s(g_snap);
    for (int i = 0; i < s->n; ++i) {
        const uintptr_t c = s->spec[i];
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
    if (!req) return;
    if (g_sfly.req == req) g_sfly.req = 0;
    for (Borrow& b : g_bw) if (b.req == req) b.req = 0;   // the address may be reused by a later request
    InfGuard gd;
    for (Inf& f : g_inf) if (f.req == req) { f.req = 0; InterlockedIncrement(&s_sReqDtor); }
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
            if (!r.ours && r.spec && r.owner && mem::ReadOr<uint32_t>(r.owner, 0) == kOwnerNavalVt && IsShipSpec(r.spec)) {
                ShipLibE* e = nullptr;
                for (int j = 0; j < g_shipLibN; ++j) if (g_shipLib[j].spec == r.spec && g_shipLib[j].owner == r.owner) { e = &g_shipLib[j]; break; }
                if (!e) {
                    int slot = g_shipLibN < kShipLib ? g_shipLibN++ : 0;
                    if (g_shipLibN == kShipLib && slot == 0) for (int j = 1; j < kShipLib; ++j) if (g_shipLib[j].tUs < g_shipLib[slot].tUs) slot = j;
                    e = &g_shipLib[slot];
                    *e = ShipLibE{ r.spec, 0, r.owner, 0, 0, 0, 0, false, false, {} };
                }
                e->specVt = mem::ReadOr<uint32_t>(r.spec, 0); e->ownerVt = kOwnerNavalVt; e->ctx = r.ctx; e->tUs = nowUs; e->bad = false;
                continue;
            }
            if (r.ours || !r.spec || !r.owner || !IsNpcSpec(r.spec)) continue;
            if (IsBlobSpec(r.spec)) { ++s_blobSkipped; continue; }
            LibE* e = LibFind(r.spec, r.owner);
            if (!e) {
                int slot = g_libN < kLib ? g_libN++ : 0;
                if (g_libN == kLib && slot == 0) for (int j = 1; j < kLib; ++j) if (g_lib[j].tUs < g_lib[slot].tUs) slot = j;
                e = &g_lib[slot];
                *e = LibE{ r.spec, mem::ReadOr<uint32_t>(r.spec, 0), r.owner, mem::ReadOr<uint32_t>(r.owner, 0), r.ctx, r.key, 0, nowUs, false, false, -1 };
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
            if (ship::IsShip((void*)b.ent)) {
                if (g_sfly.active && b.req && b.req == g_sfly.req0) g_sfly.ent = b.ent;
                const uint32_t cls = ship::ClassOf((void*)b.ent);
                float sp[3], sq[4]; const bool havePos = ship::Pose((void*)b.ent, sp, sq);
                const uintptr_t libSpec = (g_sfly.active && b.req && b.req == g_sfly.req0) ? g_sfly.src : b.spec;   // our builds: learn on the source
                if (libSpec) for (int j = 0; j < g_shipLibN; ++j) if (g_shipLib[j].spec == libSpec) {
                    if (cls) g_shipLib[j].cls = cls;
                    if (havePos) { memcpy(g_shipLib[j].spawn, sp, sizeof(sp)); g_shipLib[j].haveSpawn = true; }
                }
                continue;
            }
            if (!b.spec) continue;
            const uint16_t arch = npc::ArchOf((void*)b.ent);
            if (!arch) continue;
            const uint32_t kr = mem::ReadOr<uint32_t>(b.ent + 0x9C, 0);   // entity +0x9C: kind & 7, role >> 3 & 0x3F (npc.h)
            const bool fighter = ((kr & 7u) == 2 || (kr & 7u) == 3) && npc::IsFighterRole((int)((kr >> 3) & 0x3Fu));
            const int ft = npc::FighterType((void*)b.ent);
            for (int j = 0; j < g_libN; ++j) if (g_lib[j].spec == b.spec) { g_lib[j].arch = arch; g_lib[j].fighter = fighter; g_lib[j].ftype = (int8_t)ft; }
        }
        if (n < 128) break;
    }
    for (const LONG pos = g_dyingPos; g_dyingRead < pos; ++g_dyingRead) {
        const uintptr_t sp = g_dying[g_dyingRead & 255];
        for (int j = 0; j < g_libN; ++j) if (g_lib[j].spec == sp) g_lib[j].bad = true;
        for (int j = 0; j < g_shipLibN; ++j) if (g_shipLib[j].spec == sp) g_shipLib[j].bad = true;
    }
    {   // the ship redirect snapshot: library ship specs not known dead, newest first is not needed (any armed one will do)
        ShipSnap& ss = g_shipSnap.BeginWrite();
        ss.n = 0;
        for (int j = 0; j < g_shipLibN && ss.n < kShipSnap; ++j) if (!g_shipLib[j].bad) { ss.spec[ss.n] = g_shipLib[j].spec; ss.cls[ss.n] = g_shipLib[j].cls; ++ss.n; }
        g_shipSnap.Publish();
    }
    // the redirect snapshot: valid armed specs, newest first
    Snap& s = g_snap.BeginWrite();
    s.n = 0;
    for (int j = 0; j < g_libN && s.n < kSnap; ++j) if (!g_lib[j].bad && g_lib[j].arch) s.spec[s.n++] = g_lib[j].spec;
    g_snap.Publish();
}

// pass 0: the class and the spawn-key hint; 1: the class; 2 (S-handover run 5: Havana's blob spawners pick different
// soldier classes per copy, 15 of 20 host wants had no spec of the class): any fighter spec. The replica then looks like
// another soldier at the owner's guard's place, driven by it (visual parity is step 3E).
// Type gate ([Coop] FighterType, bug 4: an agile replica for a regular guard): with a wanted type 2..11, a spec whose last
// body had another known type never fits, and the any-fighter pass takes only a spec of exactly that type.
bool Fits(const LibE& e, int pass, uint16_t arch, uint64_t key, int8_t ftype) {
    if (e.bad || !e.arch) return false;
    if (ftype >= 2 && e.ftype >= 2 && e.ftype != ftype) return false;
    if (pass == 2) return e.fighter && (ftype < 2 || e.ftype == ftype);
    if (e.arch != arch) return false;
    return pass == 1 || (key && e.key && (e.key == key || spawnkey::Near(e.key, key)));
}
uint32_t s_typeFallback = 0;   // [Coop] FighterTypeFallback: picks of another fight type
bool Pick(uint16_t arch, uint64_t key, int8_t ftype, LibE* out);
bool PickTyped(uint16_t arch, uint64_t key, int8_t ftype, LibE* out) {
    for (int pass = 0; pass < 3; ++pass) {
        int best = -1;
        for (int j = 0; j < g_libN; ++j) {
            LibE& e = g_lib[j];
            if (!Fits(e, pass, arch, key, ftype)) continue;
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
                if (c.tUs >= lim || !Fits(c, pass, arch, key, ftype)) continue;
                if (nb < 0 || c.tUs > g_lib[nb].tUs) nb = j;
            }
            best = nb;
        }
    }
    return false;
}
// Two-machine run 2: with FighterType a guard of a type no spec here had got no body at all (noSpec 11 of 12 wants).
bool Pick(uint16_t arch, uint64_t key, int8_t ftype, LibE* out) {
    if (PickTyped(arch, key, ftype, out)) return true;
    if (ftype < 2 || !Cfg().fighterTypeFallback || !PickTyped(arch, key, (int8_t)-1, out)) return false;
    ++s_typeFallback;
    return true;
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

// v1 SpawnLibPickShip: the newest valid, armed, usable spec of the class, else of unknown class (never another known one).
bool SpawnsNear(const ShipLibE& e) {
    if (!g_haveAvoid || !e.haveSpawn) return false;
    const float dx = e.spawn[0] - g_avoid[0], dy = e.spawn[1] - g_avoid[1];
    return dx * dx + dy * dy < g_avoidR2;
}
// 4b-E: the player ship's template into the clone's SpawnShipParams (spawnlib.h). False: nothing changed.
bool SetJackTemplate(uintptr_t clone, uint32_t tag) {
    const uintptr_t arr = mem::ReadOr<uintptr_t>(clone + 0x2C, 0);
    const uintptr_t params = arr ? mem::ReadOr<uintptr_t>(arr, 0) : 0;
    const uintptr_t psm = mem::ReadOr<uintptr_t>(0x04DEEDDCu, 0);
    uintptr_t hc = psm ? mem::ReadOr<uintptr_t>(psm + 0x48C, 0) : 0;
    const uint32_t obj = hc ? mem::ReadOr<uint32_t>(hc, 0) : 0;
    const int32_t  flg = hc ? mem::ReadOr<int32_t>(hc + 8, 0) : 0;
    if (!params || mem::ReadOr<uint32_t>(params, 0) != kShipParamsVt || !Readable(params, 0x18) || !hc || hc == 0x04DD5F8Cu ||
        !obj || flg >= 0) {   // an unloaded handle (h[2] >= 0) has no object: sub_13094F0 skips the empty one (0x01309516)
        LOGW("[Spawn] jackdaw template refused: params %08X psm %08X hc %08X obj %08X flags %08X\n", (uint32_t)params, (uint32_t)psm,
             (uint32_t)hc, obj, (uint32_t)flg);
        return false;
    }
    const uint32_t before = mem::ReadOr<uint32_t>(params + 0x10, 0);
    // S-ghost-build run 1: with the AI spec's tags left in place the build stayed class 1: SpawnShipParams' own template
    // step (vt 0x0270A538 slot 32, sub_46D6F0) picks by the tag array first and falls back to the +0x10 handle only when
    // that yields none (0x0046D830). The engine's player path clears the tags before setting the template (0x0130960E:
    // lea ecx,[edi+30h]; call sub_415E80, the array reset), so do the same, in the same order.
    const uint16_t tags = mem::ReadOr<uint16_t>(params + 0x36, 0);
    ((void(__thiscall*)(uintptr_t))0x00415E80)(params + 0x30);
    ((void(__thiscall*)(uintptr_t, uintptr_t*))0x00469CC0)(params, &hc);
    LOGI("[Spawn] jackdaw tags cleared: %u -> %u\n", (unsigned)tags, (unsigned)mem::ReadOr<uint16_t>(params + 0x36, 0));
    const uint32_t after = mem::ReadOr<uint32_t>(params + 0x10, 0);
    LOGI("[Spawn] jackdaw template on params %08X: hc %08X (object %08X vt %08X), +0x10 %08X -> %08X, +0x0C %08X\n", (uint32_t)params,
         (uint32_t)hc, obj, mem::ReadOr<uint32_t>(obj, 0), before, after, mem::ReadOr<uint32_t>(params + 0x0C, 0));
    // [Coop] PeerShipLook: sub_469CC0 just freed and cleared +0x14; the engine's player path sets its RowSelector next
    // (0x01309651..0x01309671). The provider's selector (the partner's group tags) goes there the same way.
    g_jackSelSet = false; g_jackSetHash = 0;
    if (g_jackLook && after == (uint32_t)hc) {
        uint32_t h = 0;
        if (const uintptr_t rs = g_jackLook(tag, &h)) {
            shiplook::SetSelector(params, rs);
            g_jackSelSet = mem::ReadOr<uintptr_t>(params + 0x14, 0) == rs; g_jackSetHash = h;
            LOGI("[Spawn] jackdaw selector %08X on params %08X for tag %08X: set %d hash %08X\n", (uint32_t)rs, (uint32_t)params, tag,
                 g_jackSelSet ? 1 : 0, h);
        }
    }
    return after == (uint32_t)hc;
}

// [Coop] ShipLook: the host's template and row selection on a replay clone, the Jackdaw route above with the host's ids:
// the tags cleared (sub_415E80(params+0x30), as 0x0130960E), the template set (sub_469CC0(params, &hc), 0x01309628; it
// frees +0x14), then a RowSelector whose builder (+0x10) is the host's and whose group tags are the host's at +0x14
// (sub_872BF0, as 0x01309671). The build's template step then takes +0x88 = +0x10 and copies +0x14 into +0x3C
// (sub_46D6F0 0x0046D836..0x0046D8BC), and sub_46D8E0 builds from that selector's +0x10. Handles by id: sub_A0BE50
// (ecx 0x04DD5FA0, id lo, id hi, obj 0; a hard reference, +8 count +1) - used only when already resident (h[2] < 0 and an
// object): nothing is loaded here. Our references go back the engine's way (lock xadd [hc+8], -1; at 0 in the low 24 bits
// sub_A0C160(ecx 0x04DD5FA0, hc); 0x0040E72D..0x0040E745). False: nothing changed (the clone builds by class).
uintptr_t HandleRef(uint64_t id) {
    if (!id) return 0;
    return ((uintptr_t(__thiscall*)(uintptr_t, uint32_t, uint32_t, uint32_t))0x00A0BE50)(0x04DD5FA0u, (uint32_t)id, (uint32_t)(id >> 32), 0);
}
void HandleUnref(uintptr_t hc) {
    if (!hc) return;
    const LONG left = InterlockedDecrement((volatile LONG*)(hc + 8));
    if ((left & 0xFFFFFF) == 0) ((void(__thiscall*)(uintptr_t, uintptr_t))0x00A0C160)(0x04DD5FA0u, hc);
}
bool SetAiLook(uintptr_t clone, uint32_t tag, const shipwire::Look& lk) {
    const uintptr_t arr = mem::ReadOr<uintptr_t>(clone + 0x2C, 0);
    const uintptr_t params = arr ? mem::ReadOr<uintptr_t>(arr, 0) : 0;
    if (!params || mem::ReadOr<uint32_t>(params, 0) != kShipParamsVt || !Readable(params, 0x98) || !lk.tplId) return false;
    uintptr_t hcT = HandleRef(lk.tplId);
    uintptr_t hcS = HandleRef(lk.selId ? lk.selId : lk.tplId);
    const bool okT = hcT && hcT != 0x04DD5F8Cu && mem::HandleObject((const void*)hcT);
    const bool okS = hcS && hcS != 0x04DD5F8Cu && mem::HandleObject((const void*)hcS);
    bool done = false;
    if (okT && okS) {
        const uint16_t tags = mem::ReadOr<uint16_t>(params + 0x36, 0);
        ((void(__thiscall*)(uintptr_t))0x00415E80)(params + 0x30);
        ((void(__thiscall*)(uintptr_t, uintptr_t*))0x00469CC0)(params, &hcT);
        int missed = 0;
        const uintptr_t rs = shiplook::MakeSelectorWith(params + 0x3C, hcS, lk.keys, lk.n, &missed);
        if (rs) shiplook::SetSelector(params, rs);
        done = mem::ReadOr<uintptr_t>(params + 0x10, 0) == hcT;
        LOGI("[ShipLook] replay tag %08X: tags %u -> %u, template %016llX set %d, selector %016llX keys %d missed %d rs %08X\n", tag,
             (unsigned)tags, (unsigned)mem::ReadOr<uint16_t>(params + 0x36, 0), (unsigned long long)lk.tplId, done ? 1 : 0,
             (unsigned long long)lk.selId, lk.n, missed, (uint32_t)rs);
    } else {
        LOGI("[ShipLook] replay tag %08X: template %016llX resident %d, selector %016llX resident %d: built by class\n", tag,
             (unsigned long long)lk.tplId, okT ? 1 : 0, (unsigned long long)lk.selId, okS ? 1 : 0);
    }
    HandleUnref(hcT); HandleUnref(hcS);
    return done;
}

bool ShipPick(uint32_t cls, ShipLibE* out) {
    for (int pass = 0; pass < 4; ++pass) {   // 0: class, far spawn; 1: unknown class, far spawn; 2-3: the same, any spawn
        const uint32_t want = (pass & 1) == 0 ? cls : 0;
        const bool farOnly = pass < 2;
        uint64_t lim = ~0ull;
        for (;;) {
            int best = -1;
            for (int j = 0; j < g_shipLibN; ++j) {
                const ShipLibE& e = g_shipLib[j];
                if (e.bad || e.cls != want || e.tUs >= lim || (farOnly && SpawnsNear(e))) continue;
                if (best < 0 || e.tUs > g_shipLib[best].tUs) best = j;
            }
            if (best < 0) break;
            ShipLibE& e = g_shipLib[best];
            lim = e.tUs;
            if (!ShipSpecValid(e)) { e.bad = true; ++s_sBadSpec; continue; }
            // The source is only cloned (ShipTick): its own slot, arming and request state are never touched, so a spec
            // the engine's requester is waiting on is as good a source as an idle one (runs 9, 11, 15 crashed borrowing one).
            if (SpawnsNear(e)) ++s_sNearSpawn;
            *out = e; return true;
        }
    }
    return false;
}

void ShipTick(uint64_t nowUs) {
    if (g_sfly.active) {
        if (g_sfly.ent) {
            const uint32_t got = ship::ClassOf((void*)g_sfly.ent);
            if (got != g_sfly.cls) { ++s_sClassMiss; NoteShipFail(g_sfly.cls, nowUs); }   // v1: a miss counts toward give-up
            if (g_sfly.jack) {   // 4b-E: never to the AI-ship binding
                g_jackEnt = g_sfly.ent; g_jackTag = g_sfly.tag; g_jackGen = g_sfly.gen;
                ++g_jackRb.seq; g_jackRb.tag = g_sfly.tag; g_jackRb.ent = (void*)g_sfly.ent; g_jackRb.selSet = g_jackSelSet;
                g_jackRb.setHash = g_jackSetHash;
                if (InterlockedExchange(&g_jackRbReady, 0)) { g_jackRb.n = g_jackRbN; if (g_jackRbN > 0) memcpy(g_jackRb.keys, g_jackRbKeys, 4u * (size_t)g_jackRbN); }
                else g_jackRb.n = -2;   // the build job never saw this clone
            }
            else if (g_sdoneN < kShipDone) g_sdone[g_sdoneN++] = ShipDone{ g_sfly.tag, got, g_sfly.gen, (void*)g_sfly.ent };
            ++s_sBuilt; g_sfly.active = false; g_sfly.req = 0;
            ship::WatchShip((void*)g_sfly.ent);
            CrashCtx::Crumb("ship built", (uint32_t)g_sfly.ent, g_sfly.tag);
            LOGI("[Spawn] ship built tag %08X want %u got %u ent %08X dt %llu ms | ownerSwap %ld miss %ld fo4 %ld fo10 %ld fo19 %ld bw restored %ld decl %ld kept %ld slot %08X\n",
                 g_sfly.tag, g_sfly.cls, got, (uint32_t)g_sfly.ent, (unsigned long long)((nowUs - g_sfly.tUs) / 1000), s_ownerSwap, s_ownerSwapMiss,
                 s_fo[4], s_fo[10], s_fo[19], s_bwRestored, s_bwRestoredDecl, s_bwKept, (uint32_t)mem::ReadOr<uintptr_t>(g_sfly.spec + 0x3C, 0));
        } else if (nowUs - g_sfly.tUs > kShipTimeoutUs) {
            ++s_sTimeouts; NoteShipFail(g_sfly.cls, nowUs); g_sfly.active = false; g_sfly.req = 0;
        } else if (!g_sfly.req) {   // the request ended: its built record may still be in the ring
            if (!g_sfly.goneUs) g_sfly.goneUs = nowUs;
            else if (nowUs - g_sfly.goneUs > 1000000) { ++s_sTimeouts; NoteShipFail(g_sfly.cls, nowUs); g_sfly.active = false; }
        }
    }
    if (nowUs - g_lastShipMaintUs >= 1000000) {   // v1 SpawnLibFire 2b: early slot return, dead entries (fallback to the dtor hook)
        g_lastShipMaintUs = nowUs;
        if (Cfg().peerShip) KeepReserve();
        for (Borrow& b : g_bw) { const uintptr_t r = b.req; if (r && nowUs - b.tUs >= kBorrowEarlyUs) { BorrowRestore(r); ++s_bwEarly; } }
        InfGuard gd;
        for (Inf& f : g_inf) {
            const uintptr_t r = f.req;
            if (r && nowUs - f.tUs > kInfDeadUs &&
                !(Readable(r, 0x14) && mem::ReadOr<uint32_t>(r, 0) == kReqVt && mem::ReadOr<uintptr_t>(r + 0x10, 0) == f.spec)) { f.req = 0; ++s_infDead; }
        }
    }
    // [Coop] ShipReplaySettleMs: S-sea-aboard run 1 (2026-11-30) crashed at 0x01A64ADA (SSrvNavigation +0xEC null in the
    // GcLShip activation sub_122D7E0, the v1 naval-s0 crash of a ship activated without its navigation step) 15 ms after
    // this replay fired a class-1 build into the world a fast travel was loading (its 6 bound hulls had just gone). After
    // each world reload: drop the wants of the old world and fire nothing until the new one has stood this long.
    if (const int settle = Cfg().shipReplaySettleMs; settle > 0) {
        const uint32_t gen = tick::WorldGen();
        if (gen != g_shipGen) {
            if (g_sqN) LOGI("[Spawn] ship replay: world gen %u -> %u, %d queued wants dropped, held %d ms\n", g_shipGen, gen, g_sqN, settle);
            s_sSettleDrop += (uint32_t)g_sqN; g_sqN = 0; g_shipGen = gen; g_shipGenUs = nowUs;
        }
        if (nowUs - g_shipGenUs < (uint64_t)settle * 1000) { if (g_sqN) ++s_sSettleHeld; return; }
    }
    if (g_sfly.active || !g_sqN || nowUs - g_lastShipFireUs < kShipGapUs) return;
    int pick = -1;
    // the partner's Jackdaw first (S-ghostgap arm 1 c, guest 271.5 s: five AI replays queued in the settle window went
    // first, 2 s apart, and the ghost came 30.6 s after the world entry instead of 15), then the oldest
    for (int i = 0; i < g_sqN; ++i) {
        if (ShipGaveUp(g_sq[i].cls, nowUs)) continue;
        if (pick < 0 || (g_sq[i].jack && !g_sq[pick].jack) || (g_sq[i].jack == g_sq[pick].jack && g_sq[i].tUs < g_sq[pick].tUs)) pick = i;
    }
    if (pick < 0) { ++s_sGaveUp; g_sqN = 0; return; }
    const ShipWant w = g_sq[pick];
    g_sq[pick] = g_sq[--g_sqN];
    ShipLibE e;
    bool picked = false;
    if (w.jack) {
        bool liveOk = true;
#ifdef AC4COOP_DEVTOOLS
        liveOk = !Cfg().devJackdawReserveOnly;
#endif
        for (int j = 0; liveOk && j < g_shipLibN && !picked; ++j) if (!g_shipLib[j].bad && ShipSpecValid(g_shipLib[j])) { e = g_shipLib[j]; picked = true; }
        if (!picked && ReserveOk()) { e = g_reserve; picked = true; ++s_sReserveUsed; LOGI("[Spawn] jackdaw from the reserve spec %08X (no live AI ship spec)\n", (uint32_t)e.spec); }
    }
    else picked = ShipPick(w.cls, &e);
    if (!picked) { ++s_sNoSpec; return; }
    const uintptr_t po = PrivateOwner();
    if (!po) { ++s_sSubmitFail; return; }
    g_lastShipFireUs = nowUs;
    // A private spec per replay, the engine's own naval model (docs/v2/evidence/ghost-lifecycle-2026-11-30.md section D):
    //  - clone: the naval manager clones its specs inside a duplication scope (0x01978A5F..0x01978A77: A2D5A0(0,1),
    //    spec->vt[3](0,0), A2F320); spec vt[3] (slot 0x01E4A284) is sub_4FECD0, a deep copy of +0x24 / +0x28 / params;
    //  - register: its spawner then calls sub_6B0570(ecx = mgr+0x30, spec) (0x01978C2D), which sets spec+0x1C (the build
    //    dereferences it unchecked, 0x00698755 / 0x0046D770), parents the children and subscribes the anchor listener.
    //    The owner interface is mgr+8 (vt 0x02708E80, ctor 0x01977AA8) and the container mgr+0x30 (vt 0x02708E60,
    //    0x01977AAF), so the container is the captured owner + 0x28;
    //  - submit: the request owns its spec (req+0x31 = 1, 0x01978C8A), so the spec dies with the request.
    // No engine requester holds the clone's slot, so there is no slot borrow and nothing to restore.
    const uintptr_t container = e.owner + 0x28;
    if (mem::ReadOr<uint32_t>(e.spec, 0) != kSpecVt || mem::ReadOr<uintptr_t>(kSpecVt + 0x0C, 0) != 0x004FECD0u ||
        mem::ReadOr<uint32_t>(container, 0) != 0x02708E60u) { ++s_sCloneFail; NoteShipFail(w.cls, nowUs); return; }
    DuplicationManager::Begin(0, 1);
    const uintptr_t clone = ((uintptr_t(__thiscall*)(uintptr_t, uint32_t, uint32_t))0x004FECD0)(e.spec, 0, 0);
    DuplicationManager::End();
    if (!clone || !Readable(clone, 0x60) || mem::ReadOr<uint32_t>(clone, 0) != kSpecVt || !IsShipSpec(clone) ||
        mem::ReadOr<uintptr_t>(clone + 0x1C, 1) != 0 || mem::ReadOr<uintptr_t>(clone + 0x3C, 1) != 0) {
        ++s_sCloneFail; NoteShipFail(w.cls, nowUs);   // leaked, never submitted
        LOGW("[Spawn] ship clone of %08X refused: %08X (+1C %08X +3C %08X)\n", (uint32_t)e.spec, (uint32_t)clone,
             (uint32_t)mem::ReadOr<uintptr_t>(clone + 0x1C, 0), (uint32_t)mem::ReadOr<uintptr_t>(clone + 0x3C, 0));
        return;
    }
    if (w.jack) { g_jackRbN = -3; g_jackSpec = clone; }   // DetBuildParams reads this build's selector (-3: it never did)
    if (w.jack && !SetJackTemplate(clone, w.tag)) { ++s_sCloneFail; return; }   // leaked, never submitted
    if (!w.jack && w.hasLook) { if (SetAiLook(clone, w.tag, w.look)) ++s_sLookSet; else ++s_sLookMiss; }   // a miss builds by class, as before
    ((void(__thiscall*)(uintptr_t, uintptr_t))0x006B0570)(container, clone);
    if (!SpecArmed(clone)) { ++s_sCloneFail; NoteShipFail(w.cls, nowUs); LOGW("[Spawn] ship clone %08X not armed after registration\n", (uint32_t)clone); return; }
    g_pendShip = PendShip{ true, clone, 0, e.owner, w.cls, nowUs, false };
    // Submit with the PRIVATE owner (sub_79B8D0 appends the request to [req+0Ch]+4, so it never sits in the engine
    // owner's container); then the real owner goes into req+0x0C for the build (OnBuiltJob swaps it back).
    spawnkey::SetOurSubmit(true);
    const char ok = ((char(__cdecl*)(uintptr_t, uintptr_t, uintptr_t, uint32_t, uint32_t))0x00569560)(clone, po, e.ctx, 0, 0);
    spawnkey::SetOurSubmit(false);
    g_pendShip.on = false;
    const uintptr_t req = spawnkey::TakeOurRequest();
    if (req && Readable(req, 0x34)) {
        InterlockedCompareExchange((volatile LONG*)(req + 0x0C), (LONG)e.owner, (LONG)po);
        *(volatile uint8_t*)(req + 0x31) = 1;   // the request owns its clone, as the engine's naval requests do
    }
    ++s_sFired;
    CrashCtx::Crumb("ship fire", w.tag, (uint32_t)req, false);
    LOGI("[Spawn] ship fire tag %08X cls %u src %08X clone %08X libCls %u owner %08X ok %d req %08X\n", w.tag, w.cls, (uint32_t)e.spec,
         (uint32_t)clone, e.cls, (uint32_t)e.owner, ok ? 1 : 0, (uint32_t)req);
    if (!ok || !req) { ++s_sSubmitFail; NoteShipFail(w.cls, nowUs); return; }
    g_sfly.spec = clone; g_sfly.src = e.spec; g_sfly.tag = w.tag; g_sfly.cls = w.cls; g_sfly.tUs = nowUs; g_sfly.goneUs = 0; g_sfly.req0 = req;
    g_sfly.ent = 0; g_sfly.jack = w.jack; g_sfly.gen = tick::WorldGen(); g_sfly.active = true; g_sfly.req = req;
}

}  // namespace

bool Install() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    g_ownedRedirect = Cfg().ownedSpecRedirect != 0;   // read here once: the spec dtor detour runs on any thread
    static const uint8_t kSpecDt[6] = { 0x55, 0x8B, 0xEC, 0x51, 0x53, 0x56 };         // push ebp; mov ebp,esp; push ecx; push ebx; push esi
    static const uint8_t kReqDt[7] = { 0x55, 0x8B, 0xEC, 0x51, 0x56, 0x8B, 0xF1 };     // push ebp; mov ebp,esp; push ecx; push esi; mov esi,ecx
    const bool a = spawnkey::Installed() &&
                   hooks::FunctionHook("spawnlib", "SpawningSpecificationDtor", 0x00501DF0, kSpecDt, sizeof(kSpecDt), (void*)&DetSpecDtor, &g_origSpecDt);
    const bool b = a && hooks::FunctionHook("spawnlib", "SpawningRequestDtor", 0x0079C640, kReqDt, sizeof(kReqDt), (void*)&DetReqDtor, &g_origReqDt);
    static const uint8_t kPlace[7] = { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x0C };   // push ebp; mov ebp,esp; push esi; mov esi,[ebp+0Ch]
    const bool c = b && hooks::FunctionHook("spawnlib", "PlaceNullGuard", 0x0056AD00, kPlace, sizeof(kPlace), (void*)&PlaceGuard, &g_origPlace);
    g_installed = a && b && c;
    if (g_installed) spawnkey::SetObservers(&OnOurRequest, &OnBuiltJob);
    s_done = g_installed ? 1 : 0;
    return g_installed;
}

bool Installed() { return g_installed; }

void Tick(uint64_t nowUs) {
    if (!g_installed) return;
    static bool s_ticked = false;   // sync/owned (replica spawns) and sync/ships (ship replay) both tick it: once per frame
    if (s_ticked && nowUs == g_nowUs) return;
    s_ticked = true;
    g_nowUs = nowUs;
    DropStale(tick::WorldGen());   // before anything reads g_fly.ent / g_sfly.ent: a body of the old world is gone
    Learn(nowUs);
    ShipTick(nowUs);
    if (g_fly.active) {
        if (g_fly.ent) {
            if (g_doneN < 16) g_done[g_doneN++] = Done{ g_fly.tag, g_fly.gen, (void*)g_fly.ent };
            ++s_built; g_fly.active = false; g_fly.req = 0;
        } else if (nowUs - g_fly.tUs > kTimeoutUs) {
            ++s_timeouts; g_fly.active = false; g_fly.req = 0;
        } else if (!g_fly.req) {   // the request ended: its built record may still be in the ring, so give it 1 s
            if (!g_fly.goneUs) g_fly.goneUs = nowUs;
            else if (nowUs - g_fly.goneUs > 1000000) { ++s_timeouts; g_fly.active = false; }
        }
    }
    const uint64_t gapUs = Cfg().spawnGapMs > 0 ? (uint64_t)Cfg().spawnGapMs * 1000 : kGapUs;   // [Coop] SpawnGapMs (v1 kGapMs 1500)
    if (g_fly.active || !g_qN || nowUs - g_lastFireUs < gapUs) return;
    const WantE w = g_q[0];
    memmove(g_q, g_q + 1, sizeof(WantE) * (size_t)(--g_qN));
    LibE e;
    if (!Pick(w.arch, w.key, w.ftype, &e)) { ++s_noSpec; return; }
    g_lastFireUs = nowUs;
    spawnkey::SetOurSubmit(true);
    const char ok = ((char(__cdecl*)(uintptr_t, uintptr_t, uintptr_t, uint32_t, uint32_t))0x00569560)(e.spec, e.owner, e.ctx, 0, 0);
    spawnkey::SetOurSubmit(false);
    const uintptr_t req = spawnkey::TakeOurRequest();
    ++s_fired;
    if (s_fireLines < 400) {   // which spec each replay uses (the 0x00637B43 crash: name its spec next time)
        ++s_fireLines;
        const uintptr_t pos = mem::ReadOr<uintptr_t>(e.spec + 0x28, 0);
        LOGI("[Spawn] fire tag %08X spec %08X posVt %08X arch %04X ftype %d/%d key %016llX ok %d req %08X\n", w.tag, (uint32_t)e.spec,
             pos ? mem::ReadOr<uint32_t>(pos, 0) : 0u, (unsigned)e.arch, (int)e.ftype, (int)w.ftype, (unsigned long long)e.key, ok ? 1 : 0, (uint32_t)req);
    }
    if (!ok || !req) { ++s_submitFail; return; }
    g_fly.spec = e.spec; g_fly.tag = w.tag; g_fly.tUs = nowUs; g_fly.goneUs = 0; g_fly.req0 = req; g_fly.ent = 0; g_fly.gen = tick::WorldGen(); g_fly.active = true; g_fly.req = req;
}

bool Want(uint16_t arch, uint64_t key, uint32_t tag, int8_t ftype) {
    if (!g_installed || !arch || !tag) return false;
    if (Pending(tag)) return true;
    bool known = false;
    for (int j = 0; j < g_libN; ++j) if (!g_lib[j].bad && (g_lib[j].arch == arch || g_lib[j].fighter)) { known = true; break; }
    if (!known) { ++s_noSpec; return false; }
    // throttle = refused calls (the caller asks again each tick); tryCap = those refused by the 2-tries-per-60-s cap (the rest: a full queue)
    if (g_qN >= kQ) { ++s_throttle; return false; }
    if (!TryAllowed(tag, g_nowUs)) { ++s_throttle; ++s_tryCap; return false; }
    g_q[g_qN++] = WantE{ arch, key, tag, g_nowUs, ftype };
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

uint32_t TypeFallbacks() { return s_typeFallback; }
Stale GetStale() { return Stale{ s_staleFly, s_staleDone }; }
Stats Get() {
    int withArch = 0; for (int j = 0; j < g_libN; ++j) if (!g_lib[j].bad && g_lib[j].arch) ++withArch;
    return Stats{ (uint32_t)g_libN, (uint32_t)withArch, s_wants, s_noSpec, s_throttle, s_fired, s_submitFail, s_built, s_timeouts,
                  s_badSpec, s_unarmed, s_busy, (uint32_t)s_dying, (uint32_t)s_redir, (uint32_t)s_redirFail, (uint32_t)s_reqGone, s_fallback, s_blobSkipped,
                  (uint32_t)s_placeNull, s_tryCap };
}

bool WantShip(uint32_t cls, uint32_t tag, const shipwire::Look* look) {
    if (!g_installed || !tag || !Replayable(cls)) return false;
    if (ShipPending(tag)) return true;
    bool known = false;
    for (int j = 0; j < g_shipLibN; ++j) if (!g_shipLib[j].bad && (g_shipLib[j].cls == cls || !g_shipLib[j].cls)) { known = true; break; }
    if (!known) { ++s_sNoSpec; return false; }
    if (ShipGaveUp(cls, g_nowUs)) { ++s_sGaveUp; return false; }
    if (g_sqN >= kShipQ || !TryAllowed(tag, g_nowUs)) { ++s_sThrottle; return false; }
    ShipWant& q = g_sq[g_sqN++];
    q = ShipWant{ cls, tag, g_nowUs, false, look != nullptr };
    if (look) q.look = *look;
    ++s_sWants;
    return true;
}

void SetShipAvoid(const float pos[3], float radiusM) {
    memcpy(g_avoid, pos, sizeof(g_avoid)); g_avoidR2 = radiusM * radiusM; g_haveAvoid = true;
}

bool WantJackdaw(uint32_t tag) {
    if (!g_installed || !tag) return false;
    if (ShipPending(tag)) return true;
    bool any = ReserveOk();
#ifdef AC4COOP_DEVTOOLS
    if (Cfg().devJackdawReserveOnly && !any) { ++s_sNoSpec; return false; }
#endif
    for (int j = 0; j < g_shipLibN && !any; ++j) if (!g_shipLib[j].bad && ShipSpecValid(g_shipLib[j])) any = true;
    if (!any) { ++s_sNoSpec; return false; }
    if (g_sqN >= kShipQ) { ++s_sThrottle; return false; }
    g_sq[g_sqN++] = ShipWant{ 7, tag, g_nowUs, true, false };   // class 7 = Jackdaw (ship.h)
    ++s_sWants;
    return true;
}

void SetJackLook(JackLookFn fn) { g_jackLook = fn; }
const JackReadback& LastJackReadback() { return g_jackRb; }

bool InstallLookReadback() {   // [Coop] PeerShipLook only: a read-only detour
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kBuild[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08 };   // push ebp; mov ebp,esp; sub esp,8 (0x0046D8E0)
    s_done = hooks::FunctionHook("spawnlib", "SpawningParamsBuild", 0x0046D8E0, kBuild, sizeof(kBuild), (void*)&DetBuildParams,
                                 (void**)&g_origBuildParams) ? 1 : 0;
    return s_done == 1;
}
static_assert(sizeof(JackReadback::keys) / 4 == shiplook::kMaxKeys, "JackReadback holds a full selection");
static_assert(shipwire::kMaxKeys == shiplook::kMaxKeys, "the ShipLook record holds a full selection");

bool EnableLookCapture() {
    if (!InstallLookReadback()) return false;
    g_lookCap.store(1, std::memory_order_release);
    return true;
}
bool TakeBuiltLook(BuiltLook* out) {
    BuiltLook* f = g_looks.Front();
    if (!f) return false;
    *out = *f; g_looks.Pop();
    return true;
}
LookStats GetLookStats() { return LookStats{ s_lookCaptured.load(), s_lookDropped.load(), s_sLookSet, s_sLookMiss }; }

uint32_t JackdawReady() { return g_jackEnt ? g_jackTag : 0u; }

void* TakeJackdaw(uint32_t* tag) {
    if (!g_jackEnt) return nullptr;
    void* e = (void*)g_jackEnt; if (tag) *tag = g_jackTag;
    g_jackEnt = 0; g_jackTag = 0;
    return e;
}

bool ShipPending(uint32_t tag) {
    if (g_sfly.active && g_sfly.tag == tag) return true;
    for (int i = 0; i < g_sqN; ++i) if (g_sq[i].tag == tag) return true;
    return false;
}

bool TakeBuiltShip(uint32_t* tag, uint32_t* cls, void** ent) {
    if (!g_sdoneN) return false;
    *tag = g_sdone[0].tag; *cls = g_sdone[0].cls; *ent = g_sdone[0].ent;
    memmove(g_sdone, g_sdone + 1, sizeof(ShipDone) * (size_t)(--g_sdoneN));
    return true;
}

ShipStats GetShips() {
    int withCls = 0; for (int j = 0; j < g_shipLibN; ++j) if (!g_shipLib[j].bad && g_shipLib[j].cls) ++withCls;
    int live = 0; for (const Inf& f : g_inf) if (f.req) ++live;
    return ShipStats{ (uint32_t)g_shipLibN, (uint32_t)withCls, s_sWants, s_sNoSpec, s_sThrottle, s_sGaveUp, s_sFired, s_sSubmitFail, s_sBuilt,
                      s_sClassMiss, s_sTimeouts, s_sBadSpec, s_sUnarmed, s_sBusy, (uint32_t)s_ownerSwap, (uint32_t)s_ownerSwapMiss,
                      (uint32_t)s_lateRestore, (uint32_t)s_bwRestored, (uint32_t)s_bwKept, s_bwEarly, (uint32_t)s_sRedir, (uint32_t)s_sRedirFail,
                      (uint32_t)s_sRedirOwned, (uint32_t)live, s_infDead, (uint32_t)s_sReqDtor, (uint32_t)s_fo[4], (uint32_t)s_fo[10],
                      (uint32_t)s_fo[19], s_sDeclSlot, s_sBusySt[0], s_sBusySt[1], s_sBusySt[2], s_sBusySt[3], (uint32_t)s_bwRestoredDecl, s_sNearSpawn, s_sCloneFail };
}

}  // namespace v2::engine::spawnlib

#include "puppet.h"
#include "../core/config.h"
#include "avatar.h"
#include "buildlock.h"
#include "ship.h"
#include "../core/log.h"
#include "../core/crash_ctx.h"
#include "../core/hooks.h"
#include "../core/mem.h"
#include "scimitar/World.h"
#include "scimitar/Entity.h"
#include "scimitar/EntityBuilder.h"
#include "scimitar/RowSelector.h"
#include "scimitar/DuplicationManager.h"
#include "scimitar/LoadingManager.h"
#include "scimitar/PlayerProgression.h"
#include "scimitar/HandleManager.h"
#include "scimitar/LoadingThread.h"
#include "shiplook.h"
#include "Hook.h"

#include <windows.h>
#include <intrin.h>
#include <atomic>

namespace v2::engine::puppet {
namespace {

std::atomic<void*>    g_marker{nullptr};     // the body whose AddToWorld gets its own pad slot (read by the detour)
std::atomic<int>      g_lastPad{-1};
std::atomic<uint32_t> g_guardCalls{0};

// PlayerPadManager::GetUnusedPadID 0x00744CF0: __thiscall (ecx = pad manager), one stack arg BYTE* out, retn 4. Its
// one caller, BhvAssassin::AddToWorldInternal (sub_18317F0), pre-zeroes *out and ignores the return: with no free
// candidate (the engine offers only {0}) a second body takes pad 0, the real player's. While the marker is set, the
// first empty slot of 0..7 (the pad table holds 8) is forced (v1 phase1.cpp:19442-19451).
typedef char(__fastcall* GetUnusedPad_t)(void* padMgr, void* edx, uint8_t* out);
GetUnusedPad_t g_origGetUnusedPad = nullptr;
char __fastcall MyGetUnusedPadID(void* padMgr, void* edx, uint8_t* out) {
    if (g_marker.load(std::memory_order_acquire)) {
        g_guardCalls.fetch_add(1);
        for (int i = 0; i < 8; ++i) {
            uint32_t slot = 1;
            if (mem::Read((uintptr_t)padMgr + 4 * i, &slot) && slot == 0) { *out = (uint8_t)i; g_lastPad.store(i); return 1; }
        }
    }
    return g_origGetUnusedPad(padMgr, edx, out);
}

#ifdef AC4COOP_DEVTOOLS
// Probe (crash 0x0134E162, run 24: the binding context names our live replay ship during our puppet build, whose
// template is a human 0x01E4CE90): the context getter sub_13751A0 (registered at 0x02AC37A0, reached from sub_5FD560
// 0x005FD592 via sub_79BC20's jmp; cdecl, one arg = the entity) leaves a crumb with its caller frames for every fill
// during our build and for every fill naming a watched replay ship.
thread_local bool t_inBuild = false;
typedef void*(__cdecl* CtxGetter_t)(void* ent);
CtxGetter_t g_origCtxGetter = nullptr;
void* __cdecl MyCtxGetter(void* ent) {
    if (t_inBuild || ship::Watched(ent))
        CrashCtx::Crumb(t_inBuild ? "ctx fill (our build)" : "ctx fill (replay ship)", (uint32_t)(uintptr_t)ent,
                        ent && mem::Readable(ent, 4) ? mem::ReadOr<uint32_t>((uintptr_t)ent, 0) : 0, true);
    return g_origCtxGetter(ent);
}
#endif

}  // namespace

const char* FailName(Fail f) {
    static const char* const n[] = { "none", "no world", "no player", "white room", "loading", "no builder", "no selector",
                                     "selector duplicate failed", "build produced no entity",
                                     "engine build in progress" };
    return n[(int)f];
}

bool InstallPadGuard() {
    static int s_done = -1;   // once: the spawn stress and sync/avatar both need it, and a second hook would be refused
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kPrologue[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08 };   // push ebp; mov ebp,esp; sub esp,8
    s_done = hooks::FunctionHook("puppet", "GetUnusedPadID", 0x00744CF0, kPrologue, sizeof(kPrologue),
                                 (void*)&MyGetUnusedPadID, (void**)&g_origGetUnusedPad) ? 1 : 0;
#ifdef AC4COOP_DEVTOOLS
    // push ebp; mov ebp,esp; cmp byte ptr [0x02927A10],0 (absolute operand: relocatable as is)
    static const uint8_t kCtxPro[10] = { 0x55, 0x8B, 0xEC, 0x80, 0x3D, 0x10, 0x7A, 0x92, 0x02, 0x00 };
    hooks::FunctionHook("puppet", "ctx getter probe", 0x013751A0, kCtxPro, sizeof(kCtxPro), (void*)&MyCtxGetter, (void**)&g_origCtxGetter);
#endif
    return s_done == 1;
}

int DupDepth() {
    // v1 PuppetDupDepth (phase1.cpp:694-702): TlsIndex dword 0x04DDF92C, TLS[idx] + 0x18 = the frame stack, depth at +2016.
    uint32_t idx = 0;
    if (!mem::Read(0x04DDF92Cu, &idx)) return -2;
    void** tls = (void**)__readfsdword(0x2C);
    uint32_t slot = 0, stack = 0; int32_t depth = -1;
    if (!tls || !mem::Read((uintptr_t)&tls[idx], &slot) || !slot) return -1;
    if (!mem::Read(slot + 0x18, &stack) || !stack) return -1;
    return mem::Read(stack + 2016, &depth) ? depth : -2;
}

int      LastGuardPad() { return g_lastPad.load(); }
uint32_t GuardCalls() { return g_guardCalls.load(); }

namespace {
uint64_t HandleId(const void* hc) {   // a handle container's object id (+0xC lo, +0x10 hi; HandleManager.h)
    if (!hc) return 0;
    const uint32_t lo = mem::ReadOr<uint32_t>((uintptr_t)hc + 0xC, 0), hi = mem::ReadOr<uint32_t>((uintptr_t)hc + 0x10, 0);
    return ((uint64_t)hi << 32) | lo;
}
// [Coop] PuppetLook=3 / PuppetWeapons: one reference and at most one load request per object id; the handle slot is static
// (it escapes into the queued task: sub_A2A6C0 -> sub_A29AF0, v1 review CR-2). The engine's own player load passes stream
// sub_A3FB90() and sub_A3FBA0() (0x012FA015 / 0x012FA016); no callback here: the loaded object appears in the container.
// Guest crash 2026-12-12 (run s16, dump AC4BFSP.exe.3956.dmp: ASI+0x21FBD, edi 0x2D after the build, 4 s after a swap to
// Connor's outfit): the partner's builder id was our OWN previous builder, which the swap had just let go (sub_12F9C90
// replaces [0x04DEEF94]); FindContainer still found it and we built with an object being released. So an object is used
// only through a reference of our own, taken once per id and never released (s17: outfit relay worked, no crash).
constexpr int kLoadSlots = 32;
uint64_t g_loadId[kLoadSlots] = {};
HandleContainer* g_loadSlot[kLoadSlots] = {};
bool g_loadAsked[kLoadSlots] = {};
int g_loadN = 0;
void* const* Held(uint64_t id, uint32_t vt, bool ask, bool* asked) {
    if (!id) return nullptr;
    int k = -1;
    for (int i = 0; i < g_loadN; ++i) if (g_loadId[i] == id) { k = i; break; }
    if (k < 0) {
        if (g_loadN == kLoadSlots) return nullptr;
        HandleContainer* ref = HandleManager::GetInstance()->CreateReference(id, nullptr);   // ours, never released
        if (!ref) return nullptr;
        k = g_loadN++;
        g_loadId[k] = id; g_loadSlot[k] = ref;
        return nullptr;   // never used in the frame the reference is taken
    }
    void* o = mem::HandleObject(g_loadSlot[k]);
    if (o && mem::Readable(o, 8) && (vt == 0 || mem::ReadOr<uint32_t>((uintptr_t)o, 0) == vt)) return (void* const*)&g_loadSlot[k];
    // Run s18 (2026-12-12, host dump AC4BFSP.exe.26780.dmp): our load request crashed inside sub_A2A6C0 -> sub_A29AF0 ->
    // sub_A0646A (write fault 0x24) for a weapon mesh id; the request had never run before (s17: asks=0). No load is asked
    // for other resources unless [Dev] LoadAsk=1: a resource is used only when this copy already has it loaded.
    // Builders (vtable 0x01E57790) are asked: s17 loaded a partner outfit this way (asks=1, builders=1, no fault).
    if (!ask || vt == 0 || g_loadAsked[k] || (vt != 0x01E57790u && !Cfg().devLoadAsk)) return nullptr;
    g_loadAsked[k] = true;
    const int c = Hook::CallCdeclMethod<int>(0xA3FBA0);
    LoadingThread::AddLoadTask_Callback(0, LoadingThread::GetFastLoadDataStream(), c, id, (int)&g_loadSlot[k], 0, 0, 0, 0, 0);
    if (asked) *asked = true;
    return nullptr;
}
void* LoadedBuilder(uint64_t id, bool ask, bool* asked) {
    void* const* f = Held(id, 0x01E57790u, ask, asked);
    return f ? mem::HandleObject(*f) : nullptr;
}
}  // namespace

void* const* HeldResource(uint64_t id, uint32_t vt, bool ask, bool* asked) { return Held(id, vt, ask, asked); }

int BuilderReady(uint64_t id, bool ask) {
    if (!id || id == HandleId(PlayerProgression::GetCachedBuilderHandle())) return 1;   // none, or ours: Build uses ours
    bool asked = false;
    return LoadedBuilder(id, ask, &asked) ? 1 : 0;   // 1st call: our reference; 2nd: the load ask (mode 3); then loaded
}

namespace {
uint64_t g_entAskUs = 0; int g_entAsks = 0;
}
const char* WeaponLoadName(int s) {
    static const char* const k[] = { "none", "no reference slot", "reference taken", "rate-limited", "load requested", "waiting", "loaded" };
    return s >= 0 && s <= 6 ? k[s] : "?";
}
WeaponLoad AskWeaponEntity(uint64_t id, uint64_t nowUs) {
    WeaponLoad r;
    if (!id) return r;
    int k = -1;
    for (int i = 0; i < g_loadN; ++i) if (g_loadId[i] == id) { k = i; break; }
    if (k < 0) {   // our reference first (as Held): never asked in the frame it is taken
        if (g_loadN == kLoadSlots) { r.state = WeaponLoad::NoSlot; return r; }
        HandleContainer* ref = HandleManager::GetInstance()->CreateReference(id, nullptr);   // ours, never released
        if (!ref) { r.state = WeaponLoad::NoSlot; return r; }
        k = g_loadN++;
        g_loadId[k] = id; g_loadSlot[k] = ref;
        r.state = WeaponLoad::RefTaken;
        return r;
    }
    void* o = mem::HandleObject(g_loadSlot[k]);
    if (o && mem::Readable(o, 8)) { r.state = WeaponLoad::Loaded; r.obj = o; r.vt = mem::ReadOr<uint32_t>((uintptr_t)o, 0); return r; }
    if (g_loadAsked[k]) { r.state = WeaponLoad::Waiting; return r; }
    // rate limit: one ask per id ever, 5 s apart, 8 per session
    if (g_entAsks >= 8 || (g_entAskUs && nowUs - g_entAskUs < 5000000)) { r.state = WeaponLoad::Limited; return r; }
    g_loadAsked[k] = true; g_entAskUs = nowUs; ++g_entAsks;
    // The game's own ask for a gear entity, sub_12FA080 0x012FA3D7..0x012FA3F5: sub_A2A6C0(0, sub_A3FB90(), sub_A3FBA0(), idLo,
    // idHi, &off_27F3F90 (a slot holding the null container 0x04DD5F8C), sub_12CBEB0 (keeps the handle in the entry), entry,
    // 0, 1, 0). Here: our slot instead of the null one (as the builder ask, s17), no callback, the same 0, 1, 0.
    const int c = Hook::CallCdeclMethod<int>(0xA3FBA0);
    CrashCtx::Crumb("weapon entity ask", (uint32_t)id, (uint32_t)(id >> 32));
    LoadingThread::AddLoadTask_Callback(0, LoadingThread::GetFastLoadDataStream(), c, id, (int)&g_loadSlot[k], 0, 0, 0, 1, 0);
    r.state = WeaponLoad::Asked;
    return r;
}

int OwnLook(Look* out) {
    RowSelector* sel = PlayerProgression::GetCachedSelector();
    if (!sel || !mem::Readable(sel, 0x24)) return out->n = -1;
    out->n = shiplook::SelectorKeys((uintptr_t)sel, out->keys, 52);
    out->builderId = HandleId(PlayerProgression::GetCachedBuilderHandle());
    return out->n;
}

uint64_t OwnBuilderId() { return HandleId(PlayerProgression::GetCachedBuilderHandle()); }

void* Build(Fail& why, const Look* look, LookUsed* used) {
    why = Fail::None;
    World* world = World::GetCurrentWorld();
    if (!world) { why = Fail::NoWorld; return nullptr; }
    if (avatar::InWhiteRoom(world)) { why = Fail::WhiteRoom; return nullptr; }
    if (!world->GetPlayer()) { why = Fail::NoPlayer; return nullptr; }
    if (LoadingManager::IsLoading()) { why = Fail::Loading; return nullptr; }
    RowSelector* selector = PlayerProgression::GetCachedSelector();
    void* builder = mem::HandleObject(PlayerProgression::GetCachedBuilderHandle());
    // v1 reloaded a released builder by id (reloadBuilder, 412-438, blocking the game thread up to 2 s, never run live):
    // not ported. A released builder is a refusal here.
    if (!builder || !mem::Readable(builder, 8)) { why = Fail::NoBuilder; return nullptr; }
    if (!selector || !mem::Readable(selector, 8)) { why = Fail::NoSelector; return nullptr; }
    // S-combat run 16 (guest): BuildEntityWithSelector faulted in sub_519E40 (a sorted-array search given the array -2)
    // on a later rebuild with these same caches. The builder's first dword is its vtable 0x01E57790 (v1 logged it on all
    // 1151 builds in the install's logs); a builder without it is released or reused memory: refused, retried later. (The
    // selector is not polymorphic: its first dword read 0 on all 1151, so it cannot be checked this way. Run 17 refused
    // every build with a range test on it.)
    if (mem::ReadOr<uint32_t>((uintptr_t)builder, 0) != 0x01E57790u) { why = Fail::NoBuilder; return nullptr; }
    // BuildEntityWithSelector consumes the selector it gets, so it gets a duplicate, made inside a duplication scope as
    // the engine's own sub_12F9C90 does (A2D5A0(1,0) / Duplicate / A2F320).
    RowSelector* dup = nullptr;
    if (look && look->mode >= 1 && look->n >= 0) {   // [Coop] PuppetLook: our selector's bytes with the partner's keys
        int missed = 0;
        dup = (RowSelector*)shiplook::MakeSelectorFrom((uintptr_t)selector, look->keys, look->n, &missed);
        if (used) { used->keys = dup != nullptr; used->missed = missed; }
    }
    if (look && look->mode >= 2 && look->builderId && look->builderId != HandleId(PlayerProgression::GetCachedBuilderHandle())) {
        bool asked = false;
        if (void* b = LoadedBuilder(look->builderId, look->mode >= 3, &asked)) { builder = b; if (used) used->builder = true; }
        if (used) used->loadAsked = asked;
    }
    if (!dup) {
        DuplicationManager::Begin(1, 0);
        dup = selector->Duplicate(0, 0);
        DuplicationManager::End();
    }
    if (!dup || !mem::Readable(dup, 8)) { why = Fail::DupFailed; return nullptr; }
    // [Coop] BuildLock (engine/buildlock.h, crash 0x0134E162): no engine EntityBuilder apply on another thread while ours
    // runs, else its binding context replaces ours mid-build. Busy for 20 ms: refused, retried later. (The duplicate is
    // dropped unbuilt, as on every other refusal after it.)
    if (!buildlock::TryBegin(20000)) { why = Fail::Busy; return nullptr; }
    Entity* ent = nullptr;
    CrashCtx::Crumb("puppet build", (uint32_t)(uintptr_t)builder, (uint32_t)(uintptr_t)dup);
#ifdef AC4COOP_DEVTOOLS
    {   // crash 0x0134E162 probe: the templates sub_5FAC60 chooses from (builder+0x80 default handle container; rows at
        // +0x94, u16 count +0x9A, 8 bytes each: +0 handle container, +4 the selector match), each container's object
        // (h[0] & (h[2] >> 31), as sub_5FD520 reads it) and its vtable
        static volatile uint32_t s_builder = 0, s_tpl = 0;
        static bool s_watched = false;
        if (!s_watched) { s_watched = true; CrashCtx::Watch("puppet builder", (uintptr_t)&s_builder, 0x100, true);
                          CrashCtx::Watch("puppet default template", (uintptr_t)&s_tpl, 0x110, true); }
        auto obj = [](uintptr_t hc) -> uint32_t { uint32_t o = 0, f = 0; return mem::Read(hc, &o) && mem::Read(hc + 8, &f) && (int32_t)f < 0 ? o : 0; };
        const uintptr_t b = (uintptr_t)builder;
        uint32_t dh = 0; mem::Read(b + 0x80, &dh);
        const uint32_t d = dh ? obj(dh) : 0;
        s_builder = (uint32_t)b; s_tpl = d;
        CrashCtx::Crumb("tpl default", d, d ? mem::ReadOr<uint32_t>(d, 0) : 0);
        uint16_t nr = 0; uint32_t rows = 0;
        if (mem::Read(b + 0x9A, &nr) && mem::Read(b + 0x94, &rows) && rows)
            for (uint32_t k = 0; k < nr && k < 4; ++k) {
                uint32_t rh = 0; mem::Read(rows + 8 * k, &rh);   // sub_5FAC60 returns the row; *row = its handle container
                const uint32_t o = rh ? obj(rh) : 0;
                CrashCtx::Crumb("tpl row", (k << 24) | (nr & 0xFFFF), o);
                CrashCtx::Crumb("tpl row vt", o, o ? mem::ReadOr<uint32_t>(o, 0) : 0);
            }
    }
#endif
#ifdef AC4COOP_DEVTOOLS
    t_inBuild = true;
#endif
    ((EntityBuilder*)builder)->BuildEntityWithSelector(&ent, dup);
#ifdef AC4COOP_DEVTOOLS
    t_inBuild = false;
#endif
    buildlock::End();
    CrashCtx::Crumb("puppet built", (uint32_t)(uintptr_t)ent, ent && mem::Readable(ent, 4) ? mem::ReadOr<uint32_t>((uintptr_t)ent, 0) : 0);
    if (!ent || !mem::Readable(ent, 0x50)) { why = Fail::BuildFailed; return nullptr; }
    return ent;
}

bool AddToWorld(void* ent, const float pos[3]) {
    World* world = World::GetCurrentWorld();
    if (!world || !ent) return false;
    g_marker.store(ent, std::memory_order_release);   // stays set while the body lives: its AddToWorld runs next frame
    world->AddEntity((Entity*)ent);                   // deferred by the engine to the next frame
    ship::Track(ent);                                 // [Coop] RemoveOnce (entity-lifecycle.md: runtime-built, swept at travel)
    Entity* e = (Entity*)ent;
    e->m_GlobalMatrix.M41 = pos[0]; e->m_GlobalMatrix.M42 = pos[1]; e->m_GlobalMatrix.M43 = pos[2];   // v1: SetPosition
    return true;
}

void Remove(void* ent) {
    if (!ent) return;
    CrashCtx::Crumb("puppet::Remove", (uint32_t)(uintptr_t)ent, 0);
    if (g_marker.load() == ent) g_marker.store(nullptr);
    World* world = World::GetCurrentWorld();
    if (!world) { ship::Untrack(ent); return; }
    if (ship::RemoveRequested(ent)) {   // [Coop] RemoveOnce: the engine (a travel's World sweep) already queued its removal
        LOGW("[Avatar] puppet %p: its removal is already queued (RemoveOnce); not removed again\n", ent);
        ship::Untrack(ent);
        return;
    }
    // v1 LeaveFightBeforeDespawn: entity+0x5C world, world+0x8DC FightManager, entity+0xE8 AI, ai+0x98 fighter record,
    // whose entity handle at +0x14 must be this body. RemoveFighter takes the FightManager CS: no SEH around it.
    uint32_t w = 0, fm = 0, ai = 0, rec = 0, h = 0;
    if (mem::Read((uintptr_t)ent + 0x5C, &w) && w && mem::Read(w + 0x8DC, &fm) && fm &&
        mem::Read((uintptr_t)ent + 0xE8, &ai) && ai && mem::Read(ai + 0x98, &rec) && rec && mem::Read(rec + 0x14, &h) && h &&
        mem::HandleObject((const void*)(uintptr_t)h) == ent) {
        Hook::CallClassMethod<void, void*, void*>(0x0161F420, (void*)(uintptr_t)fm, (void*)(uintptr_t)rec);
    }
    world->RemoveEntity((Entity*)ent);                // deferred by the engine
    ship::Untrack(ent);
}

}  // namespace v2::engine::puppet

// AC4Hotswap "Characters" (co-op ASI and standalone AC4Hotswap.asi; host calls through hs_env.h): harvest NPC EntityBuilder ids, and wear one as the player's model.
// Static evidence: hotswap/RE-NOTES.md "Character skins". Every engine call runs on the game thread (the co-op tick).
//
// Probe ([Hotswap] CharacterProbe=1): a pass-through hook on EntityBuilder::BuildEntityWithSelector 0x005FAC00 (the only
// xref is EntityBuilder vtable slot 17, 0x01E577D4). When it is called from the SpawningParams build sub_46D8E0 (return
// address 0x0046D928, `call [vt+0x44]` with ecx = builder, push edx = &out, push ecx = params+0x3C), the builder's handle
// is params+0x4C, so its object id is that container's +0xC/+0x10. Each build (entity, builder, id, params vtable) goes to
// a ring; the tick lists the live ones near the player.
//
// Wear ([Hotswap] CharacterSwap=1): the narrative route. sub_130B400(PPM, &worldHandle, &builderSlot) writes the world's
// WorldSpawnedCharacterInfo +0xC NarrativePlayerEntityBuilder (as ActionSetPlayerEntityBuilder's sub_11B76C0 does), then
// sub_12F2D30(world, 1, 0) asks for the player rebuild; sub_12F9C90 then loads that builder by id with the engine's loader.
// Guard: the builder must be held through puppet::HeldResource (the engine's own reference + load ask) and its object must
// have the EntityBuilder vtable 0x01E57790. Restore = the same write with the null container 0x04DD5F8C (mode 1, sub_11C2C50).
// UNVERIFIED live: whether a builder made for an NPC gives a player the game can drive (RE-NOTES live test).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <string>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>
#include "hs_chars.h"
#include "hs_game.h"
#include "../third_party/imgui/imgui.h"
#include "hs_env.h"
#include "../v2/core/mem.h"   // header-only SEH-guarded reads

#pragma intrinsic(_ReturnAddress)

namespace hs_chars {
namespace {

namespace mem = v2::mem;
// both logs: the host's (co-op) and AC4Hotswap.log (hs::LogLine); the standalone host log is a no-op
#define HS_BOTH(level, ...) (hsenv::HostLog(level, __VA_ARGS__), hs::LogLine(__VA_ARGS__))

constexpr uintptr_t kBuildVa        = 0x005FAC00;
constexpr uintptr_t kSpawnBuildRet  = 0x0046D928;   // after `call eax` in sub_46D8E0
constexpr uint32_t  kEntityBuilderVt = 0x01E57790;
constexpr uintptr_t kPpmGlobal      = 0x04DEEDDC;
constexpr uintptr_t kNullHc         = 0x04DD5F8C;
constexpr uintptr_t kHandleMgr      = 0x04DD5FA0;
constexpr uintptr_t kMakeHandle     = 0x00A0BDE0;
constexpr uintptr_t kFreeHandle     = 0x00A094D0;
constexpr uintptr_t kGetWorld       = 0x0054D4D0;
constexpr uintptr_t kWorldPlayer    = 0x0070E810;
constexpr uintptr_t kSetNarrative   = 0x0130B400;   // thiscall(PPM, HC** world, HC** builder)
constexpr uintptr_t kRespawnPlayer  = 0x012F2D30;   // stdcall(World*, char, int)
// Forge presence (credit: Kamzik123, AC4BFCommunityPatches sdk LoadingThread::IsFileInMountedForges): the load ask
// sub_A2A6C0 does not check that a mounted forge holds the id and crashes on a missing source, so ask only when
// sub_A07C30([0x04DD9268], stream, id) != -1. IDA: sub_A07C30 is thiscall(this, stream, id lo, id hi), returns -1 when no
// forge entry matches; the stream getter sub_A3FB90 only returns [0x027F6CE0].
constexpr uintptr_t kDataAccess     = 0x04DD9268;
constexpr uintptr_t kFindSource     = 0x00A07C30;
constexpr uintptr_t kFastLoadStream = 0x027F6CE0;

// ---------------------------------------------------------------- capture ring (any thread)
struct Built { void* ent; void* builder; uint64_t id; uint32_t paramsVt; };
constexpr unsigned kRing = 512;
Built g_ring[kRing];
volatile LONG g_ringN = 0;

using BuildFn = int(__thiscall*)(void*, void**, void*);
BuildFn g_orig = nullptr;

void Record(void* builder, void** out, void* sel, void* ret) {
    Built b{};
    b.builder = builder;
    mem::Read(out, &b.ent, sizeof b.ent);
    if ((uintptr_t)ret == kSpawnBuildRet && sel) {
        const uintptr_t params = (uintptr_t)sel - 0x3C;
        const uint32_t hc = mem::ReadOr<uint32_t>(params + 0x4C, 0u);
        if (hc && mem::HandleObject((const void*)(uintptr_t)hc) == builder) mem::Read((const void*)(uintptr_t)(hc + 0xC), &b.id, sizeof b.id);
        b.paramsVt = mem::ReadOr<uint32_t>(params, 0u);
    }
    if (!b.ent) return;
    const LONG i = InterlockedIncrement(&g_ringN) - 1;
    g_ring[(unsigned)i % kRing] = b;
}

int __fastcall BuildDetour(void* builder, void* /*edx*/, void** out, void* sel) {
    void* ret = _ReturnAddress();
    const int r = g_orig(builder, out, sel);
    Record(builder, out, sel, ret);
    return r;
}

// ---------------------------------------------------------------- state shared with the panel
struct Near { float dist; uint64_t id; void* ent; uint32_t paramsVt; };
struct Saved { std::string name; uint64_t id; };
std::mutex g_mx;
std::vector<Near> g_near;
std::vector<Saved> g_saved;
std::string g_status;
bool g_probe = false, g_swap = false;
char g_file[MAX_PATH] = {};

enum class Act { None, Wear, Restore };
struct Req { Act act; uint64_t id; char label[64]; };
std::vector<Req> g_reqs;   // under g_mx

void Status(const char* fmt, ...) {
    char b[300]; va_list a; va_start(a, fmt); _vsnprintf_s(b, _TRUNCATE, fmt, a); va_end(a);
    { std::lock_guard<std::mutex> l(g_mx); g_status = b; }
    hs::LogLine("[Chars] %s", b);
    hsenv::HostLog(0, "[Chars] %s", b);
}

void LoadSaved() {
    std::vector<Saved> v;
    char keys[4096] = {};
    GetPrivateProfileStringA("Characters", nullptr, "", keys, sizeof keys, g_file);
    for (const char* k = keys; *k; k += strlen(k) + 1) {
        char val[64] = {};
        GetPrivateProfileStringA("Characters", k, "", val, sizeof val, g_file);
        const uint64_t id = _strtoui64(val, nullptr, 16);
        if (id) v.push_back(Saved{k, id});
    }
    std::lock_guard<std::mutex> l(g_mx);
    g_saved = v;
}
void SaveAs(const char* name, uint64_t id) {
    char val[32]; _snprintf_s(val, _TRUNCATE, "%016llX", (unsigned long long)id);
    WritePrivateProfileStringA("Characters", name, val, g_file);
    LoadSaved();
    hs::LogLine("[Chars] saved %s = %s in %s", name, val, g_file);
}

// ---------------------------------------------------------------- engine calls (game thread, SEH-guarded)
uint32_t CallGetWorld() { __try { return ((uint32_t(__cdecl*)())kGetWorld)(); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; } }
uint32_t CallGetPlayer(uint32_t w) {
    if (!w) return 0;
    __try { return ((uint32_t(__thiscall*)(uint32_t))kWorldPlayer)(w); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
uint32_t CallMakeHandle(uint32_t obj) {
    __try { return ((uint32_t(__thiscall*)(void*, uint32_t, uint32_t, uint32_t))kMakeHandle)((void*)kHandleMgr, 0, 0, obj); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
void ReleaseHandle(uint32_t hc) {   // the engine idiom (sub_11B76C0 end): dec +4; at 0 with (+8 & 0xFFFFFF) == 0, sub_A094D0
    if (!hc || hc == kNullHc) return;
    __try {
        if (!InterlockedDecrement((volatile LONG*)(uintptr_t)(hc + 4)) && (*(volatile uint32_t*)(uintptr_t)(hc + 8) & 0xFFFFFF) == 0)
            ((void(__thiscall*)(void*, uint32_t))kFreeHandle)((void*)kHandleMgr, hc);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool CallSetNarrative(uint32_t ppm, uint32_t* worldSlot, void* const* builderSlot) {
    __try { ((void(__thiscall*)(uint32_t, uint32_t*, void* const*))kSetNarrative)(ppm, worldSlot, builderSlot); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallRespawn(uint32_t world) {
    __try { ((void(__stdcall*)(uint32_t, char, uint32_t))kRespawnPlayer)(world, 1, 0); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Player builder ids from Kamzik123's AC4BFCommunityPatches (Cheats module "Override outfit", used with the author's
// permission, 2026-12-13). Its swap is the game's ActionSetPlayerEntityBuilder mode 0 (sub_11C2BE0, list-checked by
// sub_12DD710), so these are builders with a PlayerAttributesBuilder row; here they are worn through the same narrative
// slot without that check. No NPC character (Blackbeard, Adewale, Anne, Mary) is in it; "Walpole" (30976163456) is a
// different id from "Walpole 1-3": UNVERIFIED whether it is the character's own body.
struct KnownBuilder { uint64_t id; const char* name; };
const KnownBuilder kKamzik[] = {
    {11821907168ull, "Default"}, {45806627405ull, "Altair"}, {40580630672ull, "Captain Drake"}, {40580630700ull, "Captain Morgan"},
    {41248197769ull, "Cloak 1"}, {41248197847ull, "Cloak 2"}, {41248197841ull, "Cloak 3"}, {45806627570ull, "Connor"},
    {45806627434ull, "Ezio"}, {35417784240ull, "Flash Back 1"}, {40082293678ull, "Flash Back 2"}, {32235282346ull, "Foreigner"},
    {40580630679ull, "Haytham"}, {40580630686ull, "Hunter"}, {38189378033ull, "Legend"}, {33792577160ull, "Marooned"},
    {40580630714ull, "Mayan 1st Civilization"}, {40580630721ull, "Poacher"}, {41248197817ull, "Regular 1"},
    {41248197835ull, "Regular 2"}, {41248197829ull, "Regular 3"}, {41248197823ull, "Regular 4"}, {40580630707ull, "Shark Hunter"},
    {31435962304ull, "Simple Sailor"}, {40580630658ull, "Stealth"}, {40580630665ull, "Stede Bonnet"}, {26085355659ull, "Swim"},
    {40580630643ull, "Templar Armor"}, {30976163456ull, "Walpole"}, {41248197853ull, "Walpole 1"}, {41248197865ull, "Walpole 2"},
    {41248197859ull, "Walpole 3"}, {40580630693ull, "Whaler"}, {28590678566ull, "Present Day"}, {29595990948ull, "Aveline"},
};

// 1 in a mounted forge, 0 not, -1 could not ask
int InForges(uint64_t id) {
    const uint32_t da = mem::ReadOr<uint32_t>(kDataAccess, 0u);
    if (!da) return -1;
    const uint32_t stream = mem::ReadOr<uint32_t>(kFastLoadStream, 0u);
    __try {
        return ((int(__thiscall*)(uint32_t, uint32_t, uint32_t, uint32_t))kFindSource)(da, stream, (uint32_t)id, (uint32_t)(id >> 32)) != -1 ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// 1 = written and the rebuild asked, 0 = the builder is not loaded yet (asked; try again), -1 = refused / failed.
int DoWear(uint64_t id, const char* label, bool restore) {
    const uint32_t ppm = mem::ReadOr<uint32_t>(kPpmGlobal, 0u);
    const uint32_t world = CallGetWorld();
    const uint32_t player = CallGetPlayer(world);
    if (!ppm || !world || !player) { Status("%s: no PPM / world / player (load a save first)", label); return -1; }
    if (mem::ReadOr<uint32_t>(player + 0x5C, 0u) != world) { Status("%s: player+0x5C is not the current world - not called", label); return -1; }
    static const uint32_t s_null = (uint32_t)kNullHc;
    void* const* slot = (void* const*)&s_null;
    if (!restore) {
        bool asked = false;
        slot = hsenv::HeldResource(id, kEntityBuilderVt, false);   // loaded already: no load ask needed
        if (!slot) {
            const int f = InForges(id);
            if (f != 1) {
                Status("%s: id %016llX is %s - no load asked (the engine's loader crashes on a missing source)", label,
                       (unsigned long long)id, f == 0 ? "in no mounted forge" : "not checkable (no data access yet)");
                return -1;
            }
            slot = hsenv::HeldResource(id, kEntityBuilderVt, true, &asked);
        }
        void* obj = slot ? mem::HandleObject(*slot) : nullptr;
        if (!slot || !obj) {
            Status("%s: builder %016llX not loaded yet%s - press Wear again in a few seconds", label, (unsigned long long)id,
                   asked ? " (the engine's loader was asked)" : "");
            return 0;
        }
        if (mem::Vtable(obj) != kEntityBuilderVt) {
            Status("%s: object %p of id %016llX has vtable %08X, not EntityBuilder %08X - refused", label, obj, (unsigned long long)id,
                   mem::Vtable(obj), kEntityBuilderVt);
            return -1;
        }
    }
    uint32_t worldHc = CallMakeHandle(world);
    if (!worldHc) { Status("%s: no handle for the world - not called", label); return -1; }
    const bool ok = CallSetNarrative(ppm, &worldHc, slot);
    ReleaseHandle(worldHc);
    if (!ok) { Status("%s: EXCEPTION in sub_130B400 - rebuild not asked", label); return -1; }
    const bool rok = CallRespawn(world);
    Status("%s: narrative builder of world %08X = %s, rebuild sub_12F2D30(world, 1, 0)%s (player was %08X)", label, world,
           restore ? "none (Edward)" : label, rok ? "" : " -> EXCEPTION", player);
    return rok ? 1 : -1;
}


// ---------------------------------------------------------------- [Dev] unattended steps (game thread)
// CharacterControlAt / CharacterWearAt (+ CharacterWear) / CharacterRestoreAt ("45" or "45,80"): seconds after this module's
// first tick, once each per session, only with CharacterSwap=1. A step whose builder is not loaded yet retries each second
// for 15 s. 3 s after a call the check line compares the cached player builder id (puppet::OwnBuilderId, [0x04DEEF94]) with
// the id the step wanted: that is the PASS / FAIL of the swap itself.
struct DevStep {
    enum Kind { Control, Wear, Restore } kind; int atS;
    int state = 0;   // 0 waiting, 1 retrying, 2 check pending, 3 done
    uint64_t firstTryUs = 0, nextTryUs = 0, checkUs = 0, want = 0, idBefore = 0;
    uint32_t playerBefore = 0, swapsBefore = 0; void* humanBefore = nullptr;
    char label[96] = {};
};
struct DevKeys { int controlAt = 0, wearAt = 0; char wear[64] = {}; char restoreAt[32] = {}; };
DevKeys g_dev;
std::vector<DevStep> g_steps;
uint64_t g_firstUs = 0, g_edwardId = 0;

const char* KindName(int k) { return k == DevStep::Control ? "CharacterControl" : k == DevStep::Wear ? "CharacterWear" : "CharacterRestore"; }
void DevLog(const char* fmt, ...) {
    char b[400]; va_list a; va_start(a, fmt); _vsnprintf_s(b, _TRUNCATE, fmt, a); va_end(a);
    hsenv::HostLog(0, "[Dev] %s", b);
    hs::LogLine("[Dev] %s", b);
}

// CharacterWear: "nearest" (the nearest probed NPC with an id), a saved name (AC4Hotswap.characters.ini), or a hex id.
bool ResolveWear(const char* q, uint64_t* id, char* label, size_t cap) {
    if (!_stricmp(q, "nearest")) {
        std::lock_guard<std::mutex> l(g_mx);
        for (const Near& x : g_near)
            if (x.id) {
                *id = x.id;
                _snprintf_s(label, cap, _TRUNCATE, "nearest NPC %.1f m (entity %p, params vt %08X) id %016llX", x.dist, x.ent, x.paramsVt,
                            (unsigned long long)x.id);
                return true;
            }
        return false;
    }
    {
        std::lock_guard<std::mutex> l(g_mx);
        for (const Saved& sv : g_saved)
            if (!_stricmp(sv.name.c_str(), q)) {
                *id = sv.id;
                _snprintf_s(label, cap, _TRUNCATE, "%s (saved) id %016llX", sv.name.c_str(), (unsigned long long)sv.id);
                return true;
            }
    }
    for (const KnownBuilder& k : kKamzik)
        if (!_stricmp(k.name, q)) {
            *id = k.id;
            _snprintf_s(label, cap, _TRUNCATE, "%s (Kamzik list) id %016llX", k.name, (unsigned long long)k.id);
            return true;
        }
    char* end = nullptr;
    const uint64_t v = _strtoui64(q[0] == '0' && (q[1] == 'x' || q[1] == 'X') ? q + 2 : q, &end, 16);
    if (v && end && !*end) {
        *id = v;
        _snprintf_s(label, cap, _TRUNCATE, "id %016llX", (unsigned long long)v);
        return true;
    }
    return false;
}

void RunStep(DevStep& d, uint64_t nowUs) {
    if (d.state == 3 || nowUs - g_firstUs < (uint64_t)d.atS * 1000000ull) return;
    const char* tag = KindName(d.kind);
    if (d.state == 2) {
        if (nowUs < d.checkUs) return;
        const uint64_t now = hsenv::OwnBuilderId();
        const uint32_t player = CallGetPlayer(CallGetWorld());
        const uint32_t swaps = hsenv::PlayerSwaps();
        const bool rebuilt = player != d.playerBefore || swaps != d.swapsBefore;
        const bool match = d.want && now == d.want;
        DevLog("%s check 3 s later: player entity %08X -> %08X, player human %p -> %p, swaps %u -> %u, player builder id %016llX -> %016llX "
               "(wanted %016llX) -> %s%s", tag, d.playerBefore, player, d.humanBefore, hsenv::PlayerHuman(), d.swapsBefore, swaps,
               (unsigned long long)d.idBefore, (unsigned long long)now, (unsigned long long)d.want, match && rebuilt ? "PASS" : "FAIL",
               !rebuilt ? " (no rebuild seen)" : !match ? " (builder id is not the wanted one)" : "");
        d.state = 3;
        return;
    }
    if (!g_swap) { DevLog("%s FAIL: [Hotswap] CharacterSwap=0 - not called", tag); d.state = 3; return; }
    if (nowUs < d.nextTryUs) return;
    if (!d.firstTryUs) d.firstTryUs = nowUs;
    uint64_t id = 0;
    if (d.kind == DevStep::Control) {
        id = hsenv::OwnBuilderId();
        _snprintf_s(d.label, _TRUNCATE, "Edward's own builder id %016llX", (unsigned long long)id);
        if (!id) { DevLog("%s FAIL: no cached player builder id ([0x04DEEF94])", tag); d.state = 3; return; }
    } else if (d.kind == DevStep::Wear) {
        const char* q = g_dev.wear;
        if (!q[0]) { DevLog("%s FAIL: [Dev] CharacterWear is empty", tag); d.state = 3; return; }
        if (!ResolveWear(q, &id, d.label, sizeof d.label)) {
            if (_stricmp(q, "nearest") || nowUs - d.firstTryUs > 15000000ull) {
                DevLog("%s FAIL: '%s' %s", tag, q, _stricmp(q, "nearest") ? "is no saved name and no hex id" :
                       g_probe ? "found no probed NPC with a builder id within 60 m for 15 s" : "needs [Hotswap] CharacterProbe=1");
                d.state = 3;
            } else d.nextTryUs = nowUs + 1000000ull;
            return;
        }
    } else {
        id = g_edwardId;
        _snprintf_s(d.label, _TRUNCATE, "Restore Edward (expect builder id %016llX)", (unsigned long long)id);
    }
    if (d.state == 0) {   // before values, once
        d.idBefore = hsenv::OwnBuilderId();
        d.playerBefore = CallGetPlayer(CallGetWorld());
        d.swapsBefore = hsenv::PlayerSwaps(); d.humanBefore = hsenv::PlayerHuman();
        d.state = 1;
        DevLog("%s at %d s: %s; player builder id now %016llX", tag, d.atS, d.label, (unsigned long long)d.idBefore);
    }
    d.want = id;
    const int r = DoWear(id, d.label, d.kind == DevStep::Restore);
    if (r == 0 && nowUs - d.firstTryUs < 15000000ull) { d.nextTryUs = nowUs + 1000000ull; return; }
    if (r != 1) {
        DevLog("%s fired: %s -> FAIL (%s)", tag, d.label, r == 0 ? "builder still not loaded after 15 s" : "refused or exception, see the [Chars] line");
        d.state = 3; return;
    }
    DevLog("%s fired: %s -> PASS (narrative builder written, rebuild asked)", tag, d.label);
    d.state = 2; d.checkUs = nowUs + 3000000ull;
}

void AddSteps() {
    const DevKeys& c = g_dev;
    if (c.controlAt > 0) { DevStep d{DevStep::Control, c.controlAt}; g_steps.push_back(d); }
    if (c.wearAt > 0) { DevStep d{DevStep::Wear, c.wearAt}; g_steps.push_back(d); }
    for (const char* p = c.restoreAt; p && *p;) {
        char* end = nullptr;
        const long v = strtol(p, &end, 10);
        if (end == p) { ++p; continue; }
        if (v > 0) { DevStep d{DevStep::Restore, (int)v}; g_steps.push_back(d); }
        p = end;
    }
    for (const DevStep& d : g_steps)
        HS_BOTH(0, "[Dev] %s armed at %d s after the first in-world tick%s%s%s", KindName(d.kind), d.atS, d.kind == DevStep::Wear ? ": '" : "",
             d.kind == DevStep::Wear ? c.wear : "", d.kind == DevStep::Wear ? "'" : "");
    if (!g_steps.empty() && !g_swap) HS_BOTH(1, "[Dev] Character steps armed but [Hotswap] CharacterSwap=0: each will log FAIL");
}

}  // namespace

// ---------------------------------------------------------------- public
void Init(bool probe, bool swap, const hsenv::DevCfg& dev) {
    g_dev.controlAt = dev.controlAt; g_dev.wearAt = dev.wearAt;
    strncpy_s(g_dev.wear, dev.wear ? dev.wear : "", _TRUNCATE); strncpy_s(g_dev.restoreAt, dev.restoreAt ? dev.restoreAt : "", _TRUNCATE);
    g_probe = probe; g_swap = swap;
    _snprintf_s(g_file, _TRUNCATE, "%s\\AC4Hotswap.characters.ini", hsenv::Dir());
    LoadSaved();
    if (probe) {
        static const uint8_t kExpect[7] = {0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x0C};   // push ebp; mov ebp,esp; push esi; mov esi,[ebp+0Ch]
        void* orig = nullptr;
        if (hsenv::HookFunction("EntityBuilder::BuildEntityWithSelector capture", kBuildVa, kExpect, sizeof kExpect,
                                    (void*)&BuildDetour, &orig)) {
            g_orig = (BuildFn)orig;
            HS_BOTH(0, "[Chars] probe on: builds captured at 0x005FAC00; names saved to %s", g_file);
        } else {
            g_probe = false;
            HS_BOTH(2, "[Chars] probe: the hook at 0x005FAC00 was refused (bytes differ or another hook) - probe off");
        }
    }
    AddSteps();
    if (swap) HS_BOTH(1, "[Chars] CharacterSwap on: Wear writes the narrative player builder (UNVERIFIED live; Restore Edward undoes it)");
}

void Tick(uint64_t nowUs) {
    // queued actions
    std::vector<Req> reqs;
    { std::lock_guard<std::mutex> l(g_mx); reqs.swap(g_reqs); }
    for (const Req& r : reqs) DoWear(r.id, r.label, r.act == Act::Restore);
    if (!g_firstUs) g_firstUs = nowUs;
    if (!g_edwardId) g_edwardId = hsenv::OwnBuilderId();   // the builder this session started with
    for (DevStep& d : g_steps) RunStep(d, nowUs);
    // the nearby list, once a second
    static uint64_t s_last = 0;
    if (!g_probe || nowUs - s_last < 1000000) return;
    s_last = nowUs;
    const uint32_t player = CallGetPlayer(CallGetWorld());
    float pp[3] = {};
    if (!player || !mem::Read((const void*)(uintptr_t)(player + 0x40), pp, sizeof pp)) return;
    std::vector<Near> v;
    const LONG n = g_ringN;
    const LONG from = n > (LONG)kRing ? n - (LONG)kRing : 0;
    for (LONG i = from; i < n; ++i) {
        const Built b = g_ring[(unsigned)i % kRing];
        if (!b.ent || (uint32_t)(uintptr_t)b.ent == player || !hsenv::Alive(b.ent)) continue;
        bool dup = false;
        for (const Near& x : v) if (x.ent == b.ent) { dup = true; break; }
        if (dup) continue;
        float p[3];
        if (!mem::Read((const char*)b.ent + 0x40, p, sizeof p)) continue;
        const float d = sqrtf((p[0] - pp[0]) * (p[0] - pp[0]) + (p[1] - pp[1]) * (p[1] - pp[1]) + (p[2] - pp[2]) * (p[2] - pp[2]));
        if (!(d < 60.0f)) continue;
        v.push_back(Near{d, b.id, b.ent, b.paramsVt});
    }
    std::sort(v.begin(), v.end(), [](const Near& a, const Near& b) { return a.dist < b.dist; });
    // log the nearest when it changes (the harvest line)
    static void* s_nearest = nullptr;
    if (!v.empty() && v[0].ent != s_nearest && v[0].dist < 5.0f) {
        s_nearest = v[0].ent;
        HS_BOTH(0, "[Chars] nearest built NPC %.1f m: entity %p builder id %016llX params vt %08X", v[0].dist, v[0].ent,
             (unsigned long long)v[0].id, v[0].paramsVt);
    }
    std::lock_guard<std::mutex> l(g_mx);
    g_near.swap(v);
}

void Panel() {
    static const char* const kNames[] = {"Blackbeard", "Adewale", "Anne Bonny", "Mary Read (James Kidd)", "Walpole", "Ah Tabai"};
    static int s_pick = 0;
    std::vector<Near> nearV; std::vector<Saved> saved; std::string status;
    { std::lock_guard<std::mutex> l(g_mx); nearV = g_near; saved = g_saved; status = g_status; }
    auto post = [](Act a, uint64_t id, const char* label) {
        Req r{a, id, {}}; strncpy_s(r.label, label, _TRUNCATE);
        std::lock_guard<std::mutex> l(g_mx);
        if (g_reqs.size() < 8) g_reqs.push_back(r);
    };
    ImGui::TextWrapped("Wear another character's body: the game's story-character slot (sub_130B400) + a player rebuild. "
                       "UNTESTED live. Back up your save first.");
    if (!status.empty()) ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "%s", status.c_str());
    ImGui::BeginDisabled(!g_swap);
    if (ImGui::Button("Restore Edward")) post(Act::Restore, 0, "Restore Edward");
    ImGui::SameLine();
    if (ImGui::Button("Control: Edward's own model")) {
        const uint64_t own = hsenv::OwnBuilderId();
        post(Act::Wear, own, "Control (own builder)");
    }
    ImGui::EndDisabled();
    if (!g_swap) { ImGui::SameLine(); ImGui::TextDisabled("([Hotswap] CharacterSwap=1 enables these)"); }

    ImGui::SeparatorText("Known characters");
    if (saved.empty()) ImGui::TextDisabled("none yet: stand next to one (probe on) and Save it below");
    for (size_t i = 0; i < saved.size(); ++i) {
        ImGui::PushID((int)i);
        ImGui::Text("%-24s %016llX", saved[i].name.c_str(), (unsigned long long)saved[i].id);
        ImGui::SameLine(); ImGui::BeginDisabled(!g_swap);
        if (ImGui::SmallButton("Wear")) post(Act::Wear, saved[i].id, saved[i].name.c_str());
        ImGui::EndDisabled();
        ImGui::PopID();
    }

    if (ImGui::CollapsingHeader("Player builders (list by Kamzik123, AC4BFCommunityPatches)")) {
        for (size_t i = 0; i < sizeof kKamzik / sizeof kKamzik[0]; ++i) {
            ImGui::PushID((int)i + 2000);
            ImGui::Text("%-24s %016llX", kKamzik[i].name, (unsigned long long)kKamzik[i].id);
            ImGui::SameLine(); ImGui::BeginDisabled(!g_swap);
            if (ImGui::SmallButton("Wear")) post(Act::Wear, kKamzik[i].id, kKamzik[i].name);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
    }

    ImGui::SeparatorText("Nearby built NPCs (probe)");
    if (!g_probe) { ImGui::TextDisabled("[Hotswap] CharacterProbe=1 turns the probe on (needs a restart)"); return; }
    ImGui::SetNextItemWidth(220); ImGui::Combo("save the selected row as", &s_pick, kNames, (int)(sizeof kNames / sizeof kNames[0]));
    if (ImGui::BeginTable("near", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 220))) {
        ImGui::TableSetupColumn("m"); ImGui::TableSetupColumn("builder id"); ImGui::TableSetupColumn("params vt"); ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < nearV.size() && i < 40; ++i) {
            const Near& x = nearV[i];
            ImGui::PushID((int)i + 1000);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::Text("%.1f", x.dist);
            ImGui::TableNextColumn(); if (x.id) ImGui::Text("%016llX", (unsigned long long)x.id); else ImGui::TextDisabled("(not a spawn build)");
            ImGui::TableNextColumn(); ImGui::Text("%08X", x.paramsVt);
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(!x.id);
            if (ImGui::SmallButton("Save")) SaveAs(kNames[s_pick], x.id);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

}  // namespace hs_chars

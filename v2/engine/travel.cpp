// engine/travel (travel.h).
#include "travel.h"
#include "avatar.h"
#include "world.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstring>

namespace v2::engine::travel {
namespace {

constexpr uintptr_t kTravelVa = 0x01A91BC0;    // FastTravelEntry::Travel
constexpr uintptr_t kManager = 0x04E376F4;     // FastTravelManager*
constexpr uint32_t  kNullHandle = 0x04DD5F8C;  // the engine's null handle (dword_4DD5F8C)
constexpr uint32_t  kEntryVt = 0x02719DA8;

using TravelFn = int(__thiscall*)(void* entry, void* world);
TravelFn g_orig = nullptr;
Observer g_obs = nullptr;
std::atomic<uint32_t> s_seen{0};

Seen g_ring[8]; int g_head = 0, g_n = 0;
volatile LONG g_lock = 0;
void Lock() { while (InterlockedExchange(&g_lock, 1)) YieldProcessor(); }
void Unlock() { InterlockedExchange(&g_lock, 0); }

uint32_t Mgr() { return mem::ReadOr<uint32_t>(kManager, 0u); }

// A handle's object when loaded (h[0] & (h[2] >> 31), as sub_1A91E60 reads it), else 0.
uint32_t HObj(uint32_t h) { return h && h != kNullHandle ? (uint32_t)(uintptr_t)mem::HandleObject((const void*)(uintptr_t)h) : 0u; }
uint64_t HId(uint32_t h) {
    if (!h || h == kNullHandle) return 0;
    const uint32_t lo = mem::ReadOr<uint32_t>(h + 0xC, 0u), hi = mem::ReadOr<uint32_t>(h + 0x10, 0u);
    return ((uint64_t)hi << 32) | lo;
}

// sub_1A91E60's filters on one manager slot: the entry loaded, EntryName set, TargetWorld and Portal not null.
uint32_t SlotEntry(uint32_t mgr, int i) {
    const uint32_t arr = mem::ReadOr<uint32_t>(mgr + 0x8, 0u);
    const uint32_t h = arr ? mem::ReadOr<uint32_t>(arr + 4u * (uint32_t)i, 0u) : 0u;
    const uint32_t e = HObj(h);
    if (!e || !mem::ReadOr<uint32_t>(e + 0x8, 0u)) return 0;
    if (mem::ReadOr<uint32_t>(e + 0xC, kNullHandle) == kNullHandle || mem::ReadOr<uint32_t>(e + 0x14, kNullHandle) == kNullHandle) return 0;
    return e;
}

int __fastcall MyTravel(void* entry, void*, void* world) {
    Seen s;
    Describe(entry, &s.e);
    s.caller = (uint32_t)(uintptr_t)_ReturnAddress();
    s.thread = GetCurrentThreadId();
    s_seen.fetch_add(1, std::memory_order_relaxed);
    if (g_obs) s.sent = g_obs(s);
    Lock();
    if (g_n < 8) { g_ring[(g_head + g_n) % 8] = s; ++g_n; }
    Unlock();
    return g_orig(entry, world);
}

}  // namespace

bool Install(Observer obs) {
    g_obs = obs;
    // push ebp; mov ebp,esp; push ecx; push ebx (0x01A91BC0, re-read 2026-12-01: 55 8B EC 51 53 56 57 8B F9)
    static const uint8_t kPro[5] = { 0x55, 0x8B, 0xEC, 0x51, 0x53 };
    return hooks::FunctionHook("travel", "FastTravelEntry::Travel 1A91BC0", kTravelVa, kPro, sizeof(kPro), (void*)&MyTravel, (void**)&g_orig);
}

bool Take(Seen* out) {
    Lock();
    const bool have = g_n > 0;
    if (have) { *out = g_ring[g_head]; g_head = (g_head + 1) % 8; --g_n; }
    Unlock();
    return have;
}

bool Describe(void* entry, Entry* out) {
    *out = Entry{};
    const uint32_t e = (uint32_t)(uintptr_t)entry;
    if (!e || !mem::Readable(entry, 0x20)) return false;
    out->ptr = entry;
    out->vt = mem::ReadOr<uint32_t>(e, 0u);
    out->worldId = HId(mem::ReadOr<uint32_t>(e + 0xC, 0u));
    const uint32_t rh = mem::ReadOr<uint32_t>(e + 0x10, 0u);
    out->refId = HId(rh);
    const uint32_t re = HObj(rh);
    // an Entity keeps its own handle cell at +0xC8 (engine/mapicon.h): only then is the reference an entity we can key on
    if (re && mem::ReadOr<uint32_t>(re + 0xC8, 0u) == rh) out->refEnt = (void*)(uintptr_t)re;
    out->locked = mem::ReadOr<uint8_t>(e + 0x1C, 0);
    const uint32_t np = mem::ReadOr<uint32_t>(e + 0x8, 0u);
    for (int i = 0; np && i < (int)sizeof(out->name) - 1; ++i) {
        const uint16_t c = mem::ReadOr<uint16_t>(np + 2u * (uint32_t)i, 0);
        if (!c) break;
        out->name[i] = c < 0x80 ? (char)c : '?';
    }
    return true;
}

int Count() {
    const uint32_t m = Mgr();
    return m ? mem::ReadOr<uint16_t>(m + 0xE, 0) : 0;
}

bool At(int i, Entry* out) {
    const uint32_t m = Mgr();
    if (!m || i < 0 || i >= Count()) return false;
    const uint32_t e = SlotEntry(m, i);
    return e && Describe((void*)(uintptr_t)e, out);
}

bool FindByRef(uint64_t refId, Entry* out) {
    const int n = Count();
    for (int i = 0; i < n; ++i)
        if (At(i, out) && out->refId == refId) return true;
    *out = Entry{};
    return false;
}

int FindByWorld(uint64_t worldId, Entry* out) {
    int found = 0;
    Entry e;
    const int n = Count();
    for (int i = 0; i < n; ++i)
        if (At(i, &e) && e.worldId == worldId && found++ == 0) *out = e;
    return found;
}

bool FindByName(const char* name, Entry* out) {
    const int n = Count();
    for (int i = 0; name && i < n; ++i)
        if (At(i, out) && strcmp(out->name, name) == 0) return true;
    *out = Entry{};
    return false;
}

// sub_1431E10 (the world map's "fast travel available now"), in its order:
//  1 sub_623C90(*(0x02AC1E8C)) != 0: the game state's restriction query (the first flagged item, sub_67E760) vetoes
//  2 the manager missing or its FastTravelDisabled (+0x12) set
//  3 sub_14FE700(*(0x04E04430)): a bit of that object's +0x50 bitset (index *(u16*)(*(0x029FF4DC)+0x42)) set
//  - (not replicated: the map page's own byte page+4 -> +0x70)
//  4 the world's +0x8E4 object present and its byte +0x1C bit 7 clear. UNVERIFIED that the map's object is the world:
//    the map reads sub_7EFA90(page+4 -> +0x28) where ActionFastTravel passes the current world (sub_550D80) in the same
//    argument of Travel, and both read +0x8E4 of it (sub_1A989C0 clears its bit 4 before travelling)
//  5 *(0x04DE3788) byte +0x300 clear and sub_14256F0(it) true (its +0x350 == 1, or sub_1311540(1))
int Allowed() {
    void* world = CurrentWorld();
    if (!world || avatar::InWhiteRoom(world)) return 7;
    const uint32_t gs = mem::ReadOr<uint32_t>(0x02AC1E8Cu, 0u);
    if (!gs) return 8;
    using RestrictFn = int(__thiscall*)(void*);
    if (((RestrictFn)0x00623C90u)((void*)(uintptr_t)gs)) return 1;
    const uint32_t m = Mgr();
    if (!m || mem::ReadOr<uint8_t>(m + 0x12, 1)) return 2;
    const uint32_t ui = mem::ReadOr<uint32_t>(0x04E04430u, 0u);
    if (!ui) return 9;
    using BitFn = bool(__thiscall*)(void*);
    if (((BitFn)0x014FE700u)((void*)(uintptr_t)ui)) return 3;
    const uint32_t x = mem::ReadOr<uint32_t>((uintptr_t)world + 0x8E4, 0u);
    if (x && !(mem::ReadOr<uint8_t>(x + 0x1C, 0) & 0x80)) return 4;
    const uint32_t gm = mem::ReadOr<uint32_t>(0x04DE3788u, 0u);
    if (!gm) return 10;
    using VetoFn = uint8_t(__thiscall*)(void*);
    if (!mem::ReadOr<uint8_t>(gm + 0x300, 0) && ((VetoFn)0x014256F0u)((void*)(uintptr_t)gm)) return 5;
    return 0;
}

const char* ReasonName(int r) {
    switch (r) {
        case 0: return "allowed";
        case 1: return "game-state restriction (sub_623C90)";
        case 2: return "fast travel disabled (manager +0x12) or no manager";
        case 3: return "flag sub_14FE700";
        case 4: return "world +0x8E4 flag (bit 7 of +0x1C clear)";
        case 5: return "sub_14256F0 veto";
        case 7: return "no world / white room";
        case 8: return "no game state";
        case 9: return "no 0x04E04430 object";
        case 10: return "no 0x04DE3788 object";
        default: return "?";
    }
}

bool Go(void* entry) {
    if (!g_orig || !entry) return false;
    g_orig(entry, CurrentWorld());   // the argument is never read by Travel; the callers pass the world (sub_12CF540)
    return true;
}

bool GoAnnounced(void* entry) {
    if (!g_orig || !entry) return false;
    ((TravelFn)0x01A91BC0u)(entry, CurrentWorld());
    return true;
}

uint32_t SeenCount() { return s_seen.load(std::memory_order_relaxed); }

}  // namespace v2::engine::travel

// engine/rewards (rewards.h).
#include "rewards.h"
#include "../core/spin.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <windows.h>
#include <atomic>

namespace v2::engine::rewards {
namespace {

using EnterFn   = int(__thiscall*)(void*);
using PlunderFn = int(__cdecl*)(int, int, int);
using GiveFn    = void(__cdecl*)(int, int, int, int, int, int);
using GetOutFn  = int(__thiscall*)(uint32_t*, int*);                 // sub_13AB100 / sub_13AAE40: retn 4
using HasFn     = uint8_t(__cdecl*)(const uint32_t*, uint32_t*);   // sub_17F1030: cdecl (&settingsSlot, &cell), add esp,8 at 0x1B0ABFE
using CellFn    = uint32_t*(__thiscall*)(void*, uint32_t*);          // sub_12C20A0: retn 4, returns its argument
using PlayerFn  = uint32_t(__thiscall*)(void*, uint32_t*);           // sub_12E7CE0: retn 4, the entity of a player cell
using GetFn     = int(__thiscall*)(uint32_t*, uint32_t, uint32_t*);  // sub_19DB9B0: retn 8
using ReleaseFn = int(__thiscall*)(void*, void*);                    // sub_A094D0 (HandlePoolRelease, this 0x04DD5FA0)

constexpr uint32_t kGcLShipVt = 0x026A34E8u;   // GcLShip vtable (engine/ship.h, engine/pvp Checked)
constexpr uint32_t kEmptyCell = 0x04DD5F8Cu;   // the engine's empty handle cell (sub_105B470 tests it at 0x105B476)
constexpr int      kPeers = 8;                 // net::kMaxPeers

EnterFn   g_origSupply = nullptr, g_origSurv = nullptr;
PlunderFn g_origPlunder = nullptr;
GiveFn    g_origGive = nullptr;
GatePolicy g_policy = nullptr;
std::atomic<uint32_t> g_ghostEnt[kPeers];

SpinLock g_lock;
void Lock() { g_lock.Lock(); }
void Unlock() { g_lock.Unlock(); }

GateRec g_gates[32]; int g_gHead = 0, g_gN = 0;
Plunder g_pl[8];     int g_pHead = 0, g_pN = 0;

uint32_t CellObj(uint32_t cell) { return cell ? (uint32_t)(uintptr_t)mem::HandleObject((const void*)(uintptr_t)cell) : 0; }   // mem.h

uint32_t RngSeed() {   // the global LCG the drop states roll (*0x04DD992C + 4; 0x1205B63..0x1205B7F)
    const uint32_t p = mem::ReadOr<uint32_t>(0x04DD992Cu, 0);
    return p ? mem::ReadOr<uint32_t>(p + 4, 0) : 0;
}

int GhostPeer(uint32_t ent) {
    if (!ent) return -1;
    for (int k = 0; k < kPeers; ++k) if (g_ghostEnt[k].load(std::memory_order_acquire) == ent) return k;
    return -1;
}

void ReleaseCell(uint32_t c) {   // the engine's handle release idiom (engine/faction.cpp, sub_12FEB00 0x12FECA5..0x12FECC7)
    if (c && !InterlockedDecrement((volatile LONG*)(uintptr_t)(c + 4)) && (mem::ReadOr<uint32_t>(c + 8, 1) & 0xFFFFFF) == 0)
        ((ReleaseFn)0x00A094D0u)((void*)0x04DD5FA0u, (void*)(uintptr_t)c);
}

int Gate(void* state, uint8_t kind, EnterFn orig) {
    const uint32_t gcl = state ? mem::ReadOr<uint32_t>((uintptr_t)state + 0xC, 0) : 0;
    if (!gcl || mem::ReadOr<uint32_t>(gcl, 0) != kGcLShipVt) return orig(state);
    GateRec r{};
    r.kind = kind; r.peer = -1; r.ageMs = 0xFFFFFFFFu;
    r.gcl = (void*)(uintptr_t)gcl; r.ent = (void*)(uintptr_t)mem::ReadOr<uint32_t>(gcl + 0xA4, 0);
    r.prob = mem::ReadOr<float>(gcl + (kind == kSupply ? 0xFC : 0x120), -1.0f);
    const uint32_t att = CellObj(mem::ReadOr<uint32_t>(gcl + 0x5D0, 0));
    const uint32_t info = mem::ReadOr<uint32_t>(gcl + 0x570, 0);
    const uint32_t localCell = info ? mem::ReadOr<uint32_t>(info + 0x1674, 0) : 0;   // sub_105B470: [ecx+1674h]
    const uint32_t local = localCell && localCell != kEmptyCell ? CellObj(localCell) : 0;
    if (!att) r.att = kAttNone;
    else if (local && att == local) r.att = kAttLocal;
    else if ((r.peer = (int8_t)GhostPeer(att)) >= 0) r.att = kAttGhost;
    else r.att = kAttOther;
    const bool swap = r.att == kAttGhost && local && g_policy && g_policy(r.gcl, r.ent, r.peer, &r.ageMs);
    const uint32_t s0 = RngSeed();
    int ret;
    if (swap) {
        // our ship's cell in the attacker field for this call only: a refcounted assign, as the engine's own (+1, exchange)
        volatile LONG* field = (volatile LONG*)(uintptr_t)(gcl + 0x5D0);
        InterlockedIncrement((volatile LONG*)(uintptr_t)(localCell + 4));
        const uint32_t old = (uint32_t)InterlockedExchange(field, (LONG)localCell);
        ret = orig(state);
        if ((uint32_t)InterlockedCompareExchange(field, (LONG)old, (LONG)localCell) == localCell)
            InterlockedDecrement((volatile LONG*)(uintptr_t)(localCell + 4));   // our +1 (the ship entity keeps its own)
        else
            ReleaseCell(old);   // the engine assigned a new attacker meanwhile (and released our cell's +1): drop the old one
        r.swapped = 1;
    } else {
        ret = orig(state);
    }
    const uint32_t s1 = RngSeed();
    r.rolled = s1 != s0 ? 1 : 0;
    r.roll = r.rolled ? (float)((double)(int)(s1 >> 8) * 0.000000059604652) : -1.0f;   // the engine's roll (0x1205B90)
    Lock();
    if (g_gN < 32) { g_gates[(g_gHead + g_gN) % 32] = r; ++g_gN; }
    Unlock();
    return ret;
}

int __fastcall MySupply(void* state, void*) { return Gate(state, kSupply, g_origSupply); }
int __fastcall MySurvivors(void* state, void*) { return Gate(state, kSurvivors, g_origSurv); }

// ---- plunder tap -----------------------------------------------------------------------------------------------------
std::atomic<uint32_t> g_tapTid{0};
Plunder g_cur;   // written only by the thread that owns g_tapTid

int __cdecl MyPlunder(int list, int cell, int flag) {
    uint32_t expect = 0;
    const bool mine = g_tapTid.compare_exchange_strong(expect, (uint32_t)GetCurrentThreadId());
    if (mine) g_cur = Plunder{};
    const int ret = g_origPlunder(list, cell, flag);
    if (mine) {
        if (g_cur.n || g_cur.dropped) {
            Lock();
            if (g_pN < 8) { g_pl[(g_pHead + g_pN) % 8] = g_cur; ++g_pN; }
            Unlock();
        }
        g_tapTid.store(0, std::memory_order_release);
    }
    return ret;
}

void __cdecl MyGive(int type, int cell, int count, int a4, int a5, int a6) {
    if (g_tapTid.load(std::memory_order_acquire) == (uint32_t)GetCurrentThreadId()) {
        if (g_cur.n < kMaxItems) { g_cur.type[g_cur.n] = (uint32_t)type; g_cur.count[g_cur.n] = (uint32_t)count; ++g_cur.n; }
        else ++g_cur.dropped;
    }
    g_origGive(type, cell, count, a4, a5, a6);
}

bool OurCell(uint32_t* cell) {   // as sub_12FEB00 at 0x12FEC81: ecx = *0x04DEEDDC, sub_12C20A0(&cell)
    *cell = 0;
    const uint32_t psm = mem::ReadOr<uint32_t>(0x04DEEDDCu, 0);
    if (!psm) return false;
    ((CellFn)0x012C20A0u)((void*)(uintptr_t)psm, cell);
    return *cell != 0;
}

}  // namespace

bool InstallDropGates(GatePolicy policy) {
    g_policy = policy;
    static const uint8_t kSupplyPro[6] = { 0x55, 0x8B, 0xEC, 0x51, 0x53, 0x56 };   // push ebp; mov ebp,esp; push ecx; push ebx; push esi
    static const uint8_t kSurvPro[5] = { 0x55, 0x8B, 0xEC, 0x51, 0x53 };           // push ebp; mov ebp,esp; push ecx; push ebx
    const bool a = hooks::FunctionHook("rewards", "supply drop state enter 1205B30", 0x01205B30, kSupplyPro, sizeof(kSupplyPro),
                                       (void*)&MySupply, (void**)&g_origSupply);
    const bool b = hooks::FunctionHook("rewards", "survivors drop state enter 1205E20", 0x01205E20, kSurvPro, sizeof(kSurvPro),
                                       (void*)&MySurvivors, (void**)&g_origSurv);
    return a && b;
}

bool TakeGate(GateRec* out) {
    Lock();
    const bool have = g_gN > 0;
    if (have) { *out = g_gates[g_gHead]; g_gHead = (g_gHead + 1) % 32; --g_gN; }
    Unlock();
    return have;
}

void SetGhostEntity(int peer, void* ent) {
    if (peer >= 0 && peer < kPeers) g_ghostEnt[peer].store((uint32_t)(uintptr_t)ent, std::memory_order_release);
}

bool InstallPlunderTap() {
    static const uint8_t kPlunderPro[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C };         // push ebp; mov ebp,esp; sub esp,0Ch
    static const uint8_t kGivePro[7] = { 0x55, 0x8B, 0xEC, 0x57, 0x8B, 0x7D, 0x10 };      // push ebp; mov ebp,esp; push edi; mov edi,[ebp+10h]
    const bool a = hooks::FunctionHook("rewards", "boarding plunder transfer 17F50E0", 0x017F50E0, kPlunderPro, sizeof(kPlunderPro),
                                       (void*)&MyPlunder, (void**)&g_origPlunder);
    const bool b = a && hooks::FunctionHook("rewards", "item give 17F1310", 0x017F1310, kGivePro, sizeof(kGivePro), (void*)&MyGive,
                                            (void**)&g_origGive);
    return a && b;
}

bool TakePlunder(Plunder* out) {
    Lock();
    const bool have = g_pN > 0;
    if (have) { *out = g_pl[g_pHead]; g_pHead = (g_pHead + 1) % 8; --g_pN; }
    Unlock();
    return have;
}

bool Grant(uint32_t type, uint32_t count) {
    uint32_t cell = 0;
    if (!count || !OurCell(&cell)) return false;
    // the give sub_17F50E0 makes for each plunder item (0x17F5152): sub_17F1310(type, &cell, count, 0, 0, 1); through
    // the tap's detour when it is installed (a pass-through outside sub_17F50E0)
    ((GiveFn)0x017F1310u)((int)type, (int)(uintptr_t)&cell, (int)count, 0, 0, 1);
    ReleaseCell(cell);
    return true;
}

namespace {
// The inventory pair sub_19DB9B0 (count, implementor vt+0x10) / sub_19DB9F0 (max, vt+0x14): same shape, thiscall
// (&h, type, &out), retn 8, 3 = no inventory. ActionSavePirates sub_1B49500 grants crew (56) only while count < max.
int g_lastStep = 0;
bool Query(uint32_t fn, uint32_t type, uint32_t* out) {
    *out = 0;
    uint32_t cell = 0;
    if (!OurCell(&cell)) { g_lastStep = 1; return false; }
    const uint32_t psm = mem::ReadOr<uint32_t>(0x04DEEDDCu, 0);
    const uint32_t ent = psm ? ((PlayerFn)0x012E7CE0u)((void*)(uintptr_t)psm, &cell) : 0;   // as sub_17F1310 at 0x17F1325
    ReleaseCell(cell);
    if (!ent) { g_lastStep = 2; return false; }
    const uint32_t comp = mem::ReadOr<uint32_t>(ent + 0xE8, 0);   // sub_6F5F70: *(*(ent+0xE8)+0x1C)
    uint32_t h = comp ? mem::ReadOr<uint32_t>(comp + 0x1C, 0) : 0;
    if (!h) { g_lastStep = 3; return false; }
    uint32_t v = 0;
    const int st = ((GetFn)fn)(&h, type, &v);   // 3 = no inventory (0x19DBA20)
    *out = v;
    g_lastStep = st == 3 ? 4 : 0;
    return st != 3;
}
}  // namespace

bool Count(uint32_t type, uint32_t* out) { return Query(0x019DB9B0u, type, out); }
int LastQueryStep() { return g_lastStep; }

bool Selector(int* tool, int* weapon, int* stTool, int* stWeapon) {
    *tool = *weapon = -1; *stTool = *stWeapon = -1;
    uint32_t cell = 0;
    if (!OurCell(&cell)) return false;
    const uint32_t psm = mem::ReadOr<uint32_t>(0x04DEEDDCu, 0);
    const uint32_t ent = psm ? ((PlayerFn)0x012E7CE0u)((void*)(uintptr_t)psm, &cell) : 0;
    ReleaseCell(cell);
    const uint32_t comp = ent ? mem::ReadOr<uint32_t>(ent + 0xE8, 0) : 0;   // sub_6F5F70: *(*(ent+0xE8)+0x1C)
    uint32_t h = comp ? mem::ReadOr<uint32_t>(comp + 0x1C, 0) : 0;
    if (!h) return false;
    // sub_15F6D00 (the debug HUD's WEAPON / TOOL fields) 0x15F6D29..0x15F6D47: h = sub_6F5F70(entity);
    // sub_13AAE40(&h, &weapon); sub_13AB100(&h, &tool) (thiscall, retn 4; 3 = no implementor)
    int t = -1, w = -1;
    *stWeapon = ((GetOutFn)0x013AAE40u)(&h, &w);
    *stTool = ((GetOutFn)0x013AB100u)(&h, &t);
    *tool = t; *weapon = w;
    return true;
}

int HasItem(const uint32_t* slot) {
    uint32_t cell = 0;
    if (!slot || !OurCell(&cell)) return -1;
    const int r = ((HasFn)0x017F1030u)(slot, &cell) ? 1 : 0;   // sub_1B0AB50 0x1B0ABF9: sub_17F1030(slot, cell)
    ReleaseCell(cell);
    return r;
}

bool GrantItem(const uint32_t* slot, uint32_t count) {
    uint32_t cell = 0;
    if (!slot || !count || !OurCell(&cell)) return false;
    // sub_1B0AB50 0x1B0AC05..0x1B0AC0F: sub_17F11E0(slot, cell, 1, 1, 0, 1) (cdecl, plain retn 0x17F126B): owner sub_12E7CE0 on the
    // cell, then sub_19DB2C0(slot, ...) on the player's inventory (the shop's add by settings handle). Live (hotswap thread
    // 2026-12-13): an outfit item added this way changed the worn outfit; swords / sails accepted, not yet seen.
    ((GiveFn)0x017F11E0u)((int)(uintptr_t)slot, (int)(uintptr_t)&cell, (int)count, 1, 0, 1);
    ReleaseCell(cell);
    return true;
}
bool Max(uint32_t type, uint32_t* out) { return Query(0x019DB9F0u, type, out); }

}  // namespace v2::engine::rewards

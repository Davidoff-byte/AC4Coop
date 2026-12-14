// AC4Hotswap - game side. See hs_game.h and RE-NOTES.md (every address below has its evidence there).
//
// Threading: the panel (render thread) only queues requests and copies snapshots. Every engine call happens in Pump(),
// which runs on the game thread from a jmp detour at the Human update site 0x016FAACD (the same site the co-op v2 tick
// uses: core/tick.cpp kHumanUpdateVa, stolen bytes 8B 8E 08 01 00 00 = mov ecx,[esi+108h]).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <deque>
#include <mutex>
#include "hs_game.h"

namespace hs {
namespace {

// ---------------------------------------------------------------- addresses (AC4BFSP.exe 1.08)
constexpr uintptr_t kPpmGlobal      = 0x04DEEDDC;  // PlayerProgressionManager* (ctor sub_13089C0 stores this)
constexpr uint32_t  kPpmVt          = 0x026AF650;  // PlayerProgressionManager vtable (class-info-map row)
constexpr uint32_t  kItemSettingsVt = 0x02710484;  // InventoryItemSettings vtable (placement ctor 0x019CD790)
constexpr uintptr_t kLocMgrGlobal   = 0x02AC2200;  // LocalizationManager* (getter sub_695470)
constexpr uintptr_t kLocGetString   = 0x006B1270;  // char __thiscall(LocMgr*, int id, wchar_t** out, wchar_t* = 0), retn 0Ch
constexpr uintptr_t kGetWorld       = 0x0054D4D0;  // World* __cdecl() GetCurrentWorld: [0x2AC1630]+0x50
constexpr uintptr_t kWorldPlayer    = 0x0070E810;  // Entity* __thiscall(World*) World::GetPlayer (co-op v2 engine/scimitar/World.cpp)
constexpr uintptr_t kFindCharEntity = 0x012E7CE0;  // Entity* __thiscall(PPM, HC** owner): the lookup sub_17F11E0 / sub_1032270 make
constexpr uintptr_t kCharSpawnInfo  = 0x017EB250;  // info* __cdecl(World*): the lookup sub_12F3140 makes before sub_12F2D30
constexpr uintptr_t kHandleMgr      = 0x04DD5FA0;  // handle manager (this of sub_A0BDE0 / sub_A094D0)
constexpr uintptr_t kMakeHandle     = 0x00A0BDE0;  // HandleContainer* __thiscall(mgr, u64 objId, Object*) (+1 ref)
constexpr uintptr_t kFreeHandle     = 0x00A094D0;  // void __thiscall(mgr, HandleContainer*) when refs reach 0
constexpr uintptr_t kInvAdd         = 0x017F11E0;  // void __cdecl(HC** item, HC** owner, int n, int, int, int)
constexpr uintptr_t kInvRemove      = 0x017F1440;  // void __cdecl(HC** item, HC** owner, int n, int, int)
constexpr uintptr_t kRespawnPlayer  = 0x012F2D30;
// Weapon in hand (AC4BFSP 1.08, read in IDA): sub_13905A0 cdecl(Entity*) -> Human*; sub_16A1000 thiscall(Human*, WeaponType,
// bool force) retn 8 maps the type through sub_1310B30 and runs the statechart select (the call AC4Weapons uses live);
// sub_16A11F0 thiscall(Human*) -> AssassinSelectedWeapon. Human+0x10C = weapon interface, vt+0x170 = sub_169A430
// thiscall(iface, WeaponType) -> slot (pistol types 14/26/30/31 go to vt+0x60, the rest to vt+0x70); the slot holds a
// handle to the weapon entity. WeaponComponent vt 0x027106A8: +0x30 WeaponType, +0x38 handle of its InventoryItemSettings.
constexpr uintptr_t kGetHuman       = 0x013905A0;
constexpr uintptr_t kSelectType     = 0x016A1000;
constexpr uintptr_t kGetSelected    = 0x016A11F0;
constexpr uint32_t  kWeaponVt       = 0x027106A8;
// EconomicSystemSettings [0x04E3C820] (vt 0x02729190, repository vt 0x0271CF3C at +0x3C): +0x40 SmallArray<Handle>
// InventoryItemList = every item the game knows (co-op v2 engine/itemtable.cpp AllItems / ListSlot).
constexpr uintptr_t kEssGlobal      = 0x04E3C820;
constexpr uint32_t  kEssVt          = 0x02729190, kEssRepoVt = 0x0271CF3C;  // __stdcall(World* = entity+0x5C, char 1, info+36 | 0): as sub_12F3140 / sub_11C2BE0

// PlayerProgressionManager fields (reflection descriptors of class info 0x02919EA0)
constexpr uint32_t kPpmOutfitMap   = 0x16C;  // SmallArray<OutfitItemDataMapping*>: {+0 Handle OutfitItem, +4 Handle Builder}
constexpr uint32_t kPpmCurOutfit   = 0x1FC;  // Enum CurrentPlayerOutfit
constexpr uint32_t kPpmCatRepo     = 0x208;  // InventoryItemCategoryDataRepository (embedded): +4 SmallArray<CategoryData*>
constexpr uint32_t kPpmItemRepo    = 0x214;  // InventoryItemDataRepository (embedded): +4 SmallArray<InventoryItemData*>

// ---------------------------------------------------------------- safe reads
template <class T> bool Rd(uintptr_t a, T& out) {
    if (!a) return false;
    __try { out = *(const T*)a; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> T RdOr(uintptr_t a, T d) { T v; return Rd(a, v) ? v : d; }
// Handle idiom used all over the engine: object = [hc] & ([hc+8] >> 31)
uint32_t HcObject(uint32_t hc) {
    uint32_t o = 0; int32_t f = 0;
    if (!hc || !Rd(hc, o) || !Rd(hc + 8, f)) return 0;
    return o & (uint32_t)(f >> 31);
}
// SmallArray {T* data; u16 flags; u16 count}
bool SmallArray(uintptr_t at, uint32_t& data, uint16_t& n) {
    return Rd(at, data) && Rd(at + 6, n) && (n == 0 || data);
}

// ---------------------------------------------------------------- shared state
std::mutex g_mx;
struct Req { Op op; uint32_t data; int count; };
std::deque<Req> g_reqs;
Snapshot g_snap;
std::deque<std::string> g_log;
AddResult g_lastAdd;
volatile LONG g_ticks = 0;
bool g_pump = false;
bool g_hostPump = false;   // co-op build: the co-op tick calls PumpTick(), no patch of our own
uintptr_t g_back = 0;

std::string Utf8(const wchar_t* w) {
    if (!w) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string s((size_t)n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}


// SEH wrappers: __try cannot live in a function that has C++ objects to unwind (C2712), so every engine call is here.
uint32_t CallGetWorld() {
    __try { return ((uint32_t(__cdecl*)())kGetWorld)(); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
// World::GetPlayer(GetCurrentWorld()). 0x00550D80 is NOT a player getter: it returns the World too.
uint32_t CallGetPlayer() {
    const uint32_t w = CallGetWorld();
    if (!w) return 0;
    __try { return ((uint32_t(__thiscall*)(uint32_t))kWorldPlayer)(w); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
uint32_t CallFindCharEntity(uint32_t ppm, uint32_t* ownerSlot) {
    __try { return ((uint32_t(__thiscall*)(uint32_t, uint32_t*))kFindCharEntity)(ppm, ownerSlot); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
// The player's cell: sub_12C20A0(PPM, &cell) (thiscall retn 4, +1 ref) exactly as the capture-plunder give does at
// 0x12FEC81; co-op v2 rewards::OurCell / Grant use it live. Normally it is a PPM +0x230 PlayerProgressionCharacters handle.
uint32_t CallPlayerCell(uint32_t ppm) {
    uint32_t cell = 0;
    __try { ((uint32_t*(__thiscall*)(uint32_t, uint32_t*))0x012C20A0u)(ppm, &cell); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return cell;
}
uint32_t CallCharSpawnInfo(uint32_t world) {
    __try { return ((uint32_t(__cdecl*)(uint32_t))kCharSpawnInfo)(world); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
bool CallLocText(uint32_t loc, int id, wchar_t* buf, size_t cap) {
    typedef char(__thiscall * GetStr)(void*, int, wchar_t**, wchar_t*);
    __try {
        wchar_t* out = nullptr;
        if (!((GetStr)kLocGetString)((void*)(uintptr_t)loc, id, &out, nullptr) || !out) return false;
        size_t i = 0;
        for (; i + 1 < cap && out[i]; ++i) buf[i] = out[i];
        buf[i] = 0;
        return i > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t CallMakeHandle(uint32_t obj) {
    typedef uint32_t(__thiscall * MakeHc)(void*, uint32_t, uint32_t, uint32_t);
    __try { return ((MakeHc)kMakeHandle)((void*)kHandleMgr, 0, 0, obj); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
void CallFreeHandle(uint32_t hc) {
    typedef void(__thiscall * FreeHc)(void*, uint32_t);
    __try { ((FreeHc)kFreeHandle)((void*)kHandleMgr, hc); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool CallInventory(bool add, uint32_t itemHcSlot, uint32_t* ownerHc, int count) {
    __try {
        if (add) ((void(__cdecl*)(void*, void*, int, int, int, int))kInvAdd)((void*)(uintptr_t)itemHcSlot, ownerHc, count, 1, 0, 1);
        else ((void(__cdecl*)(void*, void*, int, int, int))kInvRemove)((void*)(uintptr_t)itemHcSlot, ownerHc, count, 1, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallRespawn(uint32_t world, uint32_t infoPlus36) {
    __try { ((void(__stdcall*)(uint32_t, char, uint32_t))kRespawnPlayer)(world, 1, infoPlus36); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t CallGetHuman(uint32_t ent) {
    __try { return ent ? ((uint32_t(__cdecl*)(uint32_t))kGetHuman)(ent) : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
int CallGetSelected(uint32_t human) {
    __try { return ((int(__thiscall*)(uint32_t))kGetSelected)(human); } __except (EXCEPTION_EXECUTE_HANDLER) { return -99; }
}
bool CallSelectType(uint32_t human, int type) {
    __try { ((int(__thiscall*)(uint32_t, int, int))kSelectType)(human, type, 1); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t CallWeaponSlot(uint32_t human, int type) {
    __try {
        const uint32_t iface = human + 0x10C, vt = *(uint32_t*)iface;
        const uint32_t* r = ((uint32_t*(__thiscall*)(uint32_t, int))(*(uint32_t*)(vt + 0x170)))(iface, type);
        return r ? *r : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
bool Wr8(uintptr_t a, uint8_t v) {
    __try { *(volatile uint8_t*)a = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The game's own string lookup, exactly as its UI calls it (sub_19F1410 / sub_7F7490: out = 0, LocMgr = [0x2AC2200],
// sub_6B1270(LocMgr, id, &out, 0)). The engine string it returns is not freed here (a few hundred short strings per
// refresh at most, once per click): freeing needs the engine allocator pair [0x2AC40F0]/[0x2AC40F4] and a wrong free
// would corrupt the heap, a leak cannot.
std::string GameText(int id) {
    if (id == -1 || id == 0) return std::string();
    const uint32_t loc = RdOr<uint32_t>(kLocMgrGlobal, 0);
    if (!loc) return std::string();
    wchar_t buf[256];
    return CallLocText(loc, id, buf, 256) ? Utf8(buf) : std::string();
}

// ---------------------------------------------------------------- game-thread work
// Item rows come from every list of InventoryItemSettings handles the PlayerProgressionManager reflects (class info
// 0x02919EA0 / ProgressionCharacterData 0x0296DEC8). Each row keeps the ADDRESS of a game-owned Handle slot, because the
// inventory add/remove take `HandleContainer**` (sub_17F11E0 / sub_17F1440 read *slot). The full catalogue
// (EconomicSystemSettings +0x3C InventoryItemSettingsRepository +0x4 InventoryItemList) is not reached yet.
struct Lists { const char* name; uint32_t off; };
// Rope dart items (ids from AC4Weapons' ini, given live by it: "give rope darts: item 329B20B6A x3 ... added").
constexpr uint64_t kRopeDartTool = 0x10DA4FB8Eull;   // ACGA_WR_Player-RopeDart (the tool)
constexpr uint64_t kRopeDartPouch = 0x9428E04C9ull;  // ACGA_Upgrade_RopeDart_Pouch_1 (capacity)
constexpr uint64_t kRopeDarts = 0x329B20B6Aull;      // ACGA_Rechargeable_Rope_Darts
const Lists kPpmHandleLists[] = {
    {"InitialGained", 0xE8}, {"Pending", 0x78}, {"ShipCabin", 0xDC}, {"UncollectedOnMap", 0x200}};

void AddRow(Snapshot& s, std::vector<uint32_t>& seen, const std::vector<uint32_t>& mapped, uint32_t slot, uint32_t repo, const char* src) {
    const uint32_t hc = RdOr<uint32_t>(slot, 0);
    const uint32_t st = HcObject(hc);
    if (!st || RdOr<uint32_t>(st, 0) != kItemSettingsVt) { ++s.skipped; return; }
    for (uint32_t x : seen) if (x == st) return;
    seen.push_back(st);
    Item it;
    it.data = slot; it.repo = repo; it.settings = st; it.src = src;
    it.objId = ((uint64_t)RdOr<uint32_t>(hc + 0x10, 0) << 32) | RdOr<uint32_t>(hc + 0xC, 0);
    it.cat = RdOr<int>(st + 0x18, -1);
    it.sub = RdOr<int>(st + 0x1C, -1);
    it.nameId = RdOr<int>(st + 0x28, -1);
    it.locked = RdOr<uint8_t>(st + 0x38, 0) != 0;
    it.available = repo ? RdOr<uint8_t>(repo + 0x11, 0) != 0 : !it.locked;
    for (uint32_t m : mapped) if (m == st) { it.hasBuilder = true; break; }
    it.name = GameText(it.nameId);
    s.items.push_back(std::move(it));
}
void AddHandleArray(Snapshot& s, std::vector<uint32_t>& seen, const std::vector<uint32_t>& mapped, uint32_t arrayAt, const char* src) {
    uint32_t d = 0; uint16_t n = 0;
    if (!SmallArray(arrayAt, d, n) || n > 8000) return;
    for (uint16_t i = 0; i < n; ++i) AddRow(s, seen, mapped, d + 4u * i, 0, src);
}

void DoRefresh() {
    Snapshot s;
    s.ppm = RdOr<uint32_t>(kPpmGlobal, 0);
    if (!s.ppm || RdOr<uint32_t>(s.ppm, 0) != kPpmVt) {
        _snprintf_s(s.why, _TRUNCATE, "PlayerProgressionManager not ready (ptr %08X)", s.ppm);
    } else {
        s.currentOutfit = RdOr<int>(s.ppm + kPpmCurOutfit, -1);
        s.player = CallGetPlayer();
        std::vector<uint32_t> mapped, seen;
        uint32_t md = 0; uint16_t mn = 0;
        if (SmallArray(s.ppm + kPpmOutfitMap, md, mn) && mn < 4096)
            for (uint16_t i = 0; i < mn; ++i) {
                uint32_t row = RdOr<uint32_t>(md + 4u * i, 0);
                if (row) mapped.push_back(HcObject(RdOr<uint32_t>(row, 0)));
            }
        // 1. repository rows (have Available flags)
        uint32_t d = 0; uint16_t n = 0;
        if (SmallArray(s.ppm + kPpmItemRepo + 4, d, n) && n < 20000)
            for (uint16_t i = 0; i < n; ++i) {
                const uint32_t row = RdOr<uint32_t>(d + 4u * i, 0);
                if (row) AddRow(s, seen, mapped, row + 4, row, "repository");
            }
        // 2. outfits: OutfitItemEntityBuilderMapping rows {+0 Handle OutfitItem, +4 Handle builder}
        for (uint16_t i = 0; i < mn; ++i) {
            const uint32_t row = RdOr<uint32_t>(md + 4u * i, 0);
            if (row) AddRow(s, seen, mapped, row, 0, "outfit map");
        }
        // 3. per character: ProgressionCharacterData (+0x23C) GainedInventoryItems +0x20, LockedInventoryItems +0x28
        uint32_t cd = 0; uint16_t cn = 0;
        if (SmallArray(s.ppm + 0x23C, cd, cn) && cn < 64)
            for (uint16_t i = 0; i < cn; ++i) {
                const uint32_t c = RdOr<uint32_t>(cd + 4u * i, 0);
                if (!c) continue;
                AddHandleArray(s, seen, mapped, c + 0x20, "char gained");
                AddHandleArray(s, seen, mapped, c + 0x28, "char locked");
            }
        // 4. other PPM handle lists
        for (const auto& l : kPpmHandleLists) AddHandleArray(s, seen, mapped, s.ppm + l.off, l.name);
        // 5. the game's whole item list (EconomicSystemSettings +0x40): weapons and the rope dart items that no list above
        //    holds yet. Rows whose settings are not loaded are skipped (counted).
        const uint32_t ess = RdOr<uint32_t>(kEssGlobal, 0);
        uint32_t ed = 0; uint16_t en = 0;
        if (ess && RdOr<uint32_t>(ess, 0) == kEssVt && RdOr<uint32_t>(ess + 0x3C, 0) == kEssRepoVt && SmallArray(ess + 0x40, ed, en) && en < 8192)
            for (uint16_t i = 0; i < en; ++i) {
                const uint32_t slot = ed + 4u * i, hc = RdOr<uint32_t>(slot, 0);
                const uint64_t id = hc ? ((uint64_t)RdOr<uint32_t>(hc + 0x10, 0) << 32) | RdOr<uint32_t>(hc + 0xC, 0) : 0;
                const uint32_t st = HcObject(hc);
                const bool rope = id == kRopeDartTool || id == kRopeDartPouch || id == kRopeDarts;
                if (rope || (st && RdOr<int>(st + 0x18, -1) == 2)) AddRow(s, seen, mapped, slot, 0, rope ? "catalogue (rope dart)" : "catalogue");
            }
        s.ok = true;
    }
    std::lock_guard<std::mutex> l(g_mx);
    s.version = g_snap.version + 1;
    g_snap = std::move(s);
}

// Re-check a row's slot on the game thread (the snapshot may be stale): it must still hold a handle to the same settings.
bool StillValid(uint32_t slot, uint32_t& settings) {
    uint32_t expect = 0;
    {
        std::lock_guard<std::mutex> l(g_mx);
        for (const auto& it : g_snap.items) if (it.data == slot) { expect = it.settings; break; }
    }
    settings = HcObject(RdOr<uint32_t>(slot, 0));
    return expect && settings == expect && RdOr<uint32_t>(settings, 0) == kItemSettingsVt;
}

// The inventory owner: the ProgressionCharacter handle of the player's SpawnedProgressionCharacterInfo
// (PPM +0x2F4 WorldSpawnedCharacterInfos, 48-byte rows, +4 SmallArray<SpawnedProgressionCharacterInfo*>; info +4 Handle
// ProgressionCharacter, +8 CurrentSpawnedEntity). Accepted only if the game's own lookup sub_12E7CE0(PPM, slot) - the
// first thing sub_17F11E0 does - returns the player.
uint32_t FindOwnerSlot(uint32_t ppm, uint32_t player) {
    uint32_t wd = 0; uint16_t wn = 0;
    if (!SmallArray(ppm + 0x2F4, wd, wn) || wn > 64) return 0;
    for (uint16_t w = 0; w < wn; ++w) {
        uint32_t ld = 0; uint16_t ln = 0;
        if (!SmallArray(wd + 48u * w + 4, ld, ln) || ln > 64) continue;
        for (uint16_t i = 0; i < ln; ++i) {
            const uint32_t info = RdOr<uint32_t>(ld + 4u * i, 0);
            if (!info) continue;
            uint32_t* slot = (uint32_t*)(uintptr_t)(info + 4);
            if (CallFindCharEntity(ppm, slot) == player) return info + 4;
        }
    }
    return 0;
}

const char* ItemLabel(uint32_t data, uint32_t settings, char* buf, size_t cap) {
    std::string nm = GameText(RdOr<int>(settings + 0x28, -1));
    _snprintf_s(buf, cap, _TRUNCATE, "%s (cat %d sub %d, slot %08X)", nm.empty() ? "?" : nm.c_str(),
                RdOr<int>(settings + 0x18, -1), RdOr<int>(settings + 0x1C, -1), data);
    return buf;
}

// Add / remove through the game's own inventory requests, with the item slot and owner slot the game itself passes
// (HandleContainer** both; see sub_1B1A810 -> sub_1B0AB50 -> sub_17F11E0 / sub_17F1440).
void DoInventory(bool add, uint32_t slot, int count) {
    char lbl[256];
    uint32_t settings = 0;
    const char* what = add ? "Equip" : "Remove";
    if (!StillValid(slot, settings)) { LogLine("%s: row %08X changed - press Refresh", what, slot); return; }
    const uint32_t player = CallGetPlayer();
    if (!player) { LogLine("%s: no player entity (load a save first)", what); return; }
    const uint32_t ppm = RdOr<uint32_t>(kPpmGlobal, 0);
    ItemLabel(slot, settings, lbl, sizeof lbl);
    // Owner 1: the player cell (game getter sub_12C20A0, live-proven by co-op Grant). Owner 2 (fallback): the
    // ProgressionCharacter slot of the player's SpawnedProgressionCharacterInfo. Either must pass sub_12E7CE0 == player.
    uint32_t cell = CallPlayerCell(ppm);
    uint32_t* owner = nullptr; const char* how = "";
    if (cell && CallFindCharEntity(ppm, &cell) == player) { owner = &cell; how = "cell sub_12C20A0"; }
    else if (const uint32_t s2 = FindOwnerSlot(ppm, player)) { owner = (uint32_t*)(uintptr_t)s2; how = "spawned-info slot"; }
    bool ok = false;
    if (!owner) LogLine("%s: no owner resolves to player %08X (cell %08X -> %08X) - not called", what, player, cell, cell ? CallFindCharEntity(ppm, &cell) : 0);
    else ok = CallInventory(add, slot, owner, count);
    {
        std::lock_guard<std::mutex> l(g_mx);
        AddResult r; r.seq = g_lastAdd.seq + 1; r.called = owner != nullptr; r.ok = ok; r.player = player;
        strncpy_s(r.label, lbl, _TRUNCATE);
        g_lastAdd = r;
    }
    if (owner) LogLine("%s x%d %s (owner %s %08X -> player %08X)%s", add ? "Equip/give" : "Remove", count, lbl, how, *owner, player, ok ? "" : "  -> EXCEPTION in the game call");
    if (cell && !InterlockedDecrement((volatile LONG*)(uintptr_t)(cell + 4)) && (RdOr<uint32_t>(cell + 8, 1) & 0xFFFFFF) == 0) CallFreeHandle(cell);
}

// Unlock: the item's own runtime flags (InventoryItemSettings.Locked +0x38 = 0, InventoryItemData.Available +0x11 = 1)
// and every category's Available (+0x18). These are the reflected fields the shop / inventory read; UNVERIFIED whether
// the shop shows them as bought without a menu reopen. They are saved with the game.
void DoUnlock(uint32_t onlyData) {
    const uint32_t ppm = RdOr<uint32_t>(kPpmGlobal, 0);
    uint32_t d = 0; uint16_t n = 0; int items = 0, cats = 0;
    if (!ppm || RdOr<uint32_t>(ppm, 0) != kPpmVt || !SmallArray(ppm + kPpmItemRepo + 4, d, n)) { LogLine("Unlock: manager not ready"); return; }
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t data = RdOr<uint32_t>(d + 4u * i, 0);
        if (!data || (onlyData && data + 4 != onlyData)) continue;
        const uint32_t st = HcObject(RdOr<uint32_t>(data + 4, 0));
        if (!st || RdOr<uint32_t>(st, 0) != kItemSettingsVt) continue;
        if (Wr8(st + 0x38, 0) && Wr8(data + 0x11, 1)) ++items;
    }
    if (onlyData && !items) {   // not a repository row: clear the settings' Locked flag only
        uint32_t st = 0;
        if (StillValid(onlyData, st) && Wr8(st + 0x38, 0)) ++items;
    }
    if (!onlyData) {
        uint32_t cd = 0; uint16_t cn = 0;
        if (SmallArray(ppm + kPpmCatRepo + 4, cd, cn) && cn < 4096)
            for (uint16_t i = 0; i < cn; ++i) {
                const uint32_t c = RdOr<uint32_t>(cd + 4u * i, 0);
                if (!c) continue;
                if (Wr8(c + 0x18, 1)) ++cats;
            }
    }
    LogLine("Unlock: %d item(s) unlocked + available, %d categor%s available", items, cats, cats == 1 ? "y" : "ies");
}

// Player rebuild request, the same call the outfit listener (sub_12F3140) and sub_1C504A0 make. The rebuild step
// sub_195E320 reloads the outfit builder (sub_12F9C90) and the weapon templates (sub_12FA080).
// Arguments exactly as the outfit listener sub_12F3140: world = entity+0x5C, info = sub_17EB250(world), info+36 or 0.
void DoRebuild() {
    const uint32_t player = CallGetPlayer();
    if (!player) { LogLine("Rebuild: no player entity"); return; }
    const uint32_t world = RdOr<uint32_t>(player + 0x5C, 0);
    if (!world || world != CallGetWorld()) { LogLine("Rebuild: player+0x5C = %08X, current world %08X - not called", world, CallGetWorld()); return; }
    const uint32_t info = CallCharSpawnInfo(world);
    const bool ok = CallRespawn(world, info ? info + 36 : 0);
    LogLine("Rebuild: sub_12F2D30(world %08X, 1, %08X) player %08X%s", world, info ? info + 36 : 0, player, ok ? "" : "  -> EXCEPTION");
}


// ---------------------------------------------------------------- weapon in hand
// "In hand": the item's SubCategory is its WeaponType (InventoryItemSettings Categorization {2, WeaponType}, AC4Weapons
// survey [V]). If no weapon entity of that type carrying this item is built yet, give the item first and wait for the
// game to build it; then select the type through the game's own select (sub_16A1000, force = 1). Only types that
// sub_1310B30 maps to a selectable weapon can be held (pistols, darts and the rope dart are drawn by their own action).
uint32_t WeaponCompOf(uint32_t ent) {
    uint32_t arr = 0; uint16_t n = 0;
    if (!ent || !Rd(ent + 0x60, arr) || !arr || !Rd(ent + 0x66, n) || n > 96) return 0;
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t c = RdOr<uint32_t>(arr + 4u * i, 0);
        if (c && RdOr<uint32_t>(c, 0) == kWeaponVt) return c;
    }
    return 0;
}
// The weapon entity in the slot of `type`; *settingsOut = the InventoryItemSettings it was built from.
uint32_t WeaponInSlot(uint32_t human, int type, uint32_t* settingsOut) {
    const uint32_t ent = HcObject(CallWeaponSlot(human, type));
    const uint32_t w = WeaponCompOf(ent);
    if (settingsOut) *settingsOut = w ? HcObject(RdOr<uint32_t>(w + 0x38, 0)) : 0;
    return w && RdOr<int>(w + 0x30, -1) == type ? ent : 0;
}
struct HoldJob { int phase = 0; uint32_t slot = 0, settings = 0; int type = 0; uint64_t t0 = 0; int before = 0; char label[200] = {}; };
HoldJob g_hold;

void DoHold(uint32_t slot) {
    uint32_t settings = 0;
    if (!StillValid(slot, settings)) { LogLine("In hand: row %08X changed - press Refresh", slot); return; }
    const int cat = RdOr<int>(settings + 0x18, -1), type = RdOr<int>(settings + 0x1C, -1);
    ItemLabel(slot, settings, g_hold.label, sizeof g_hold.label);
    if (cat != 2 || !HoldableType(type)) { LogLine("In hand: %s is not a weapon type the select call takes (%s)", g_hold.label, WeaponTypeName(type)); return; }
    g_hold.phase = 1; g_hold.slot = slot; g_hold.settings = settings; g_hold.type = type; g_hold.t0 = GetTickCount64();
}

void TickHold() {
    if (!g_hold.phase) return;
    const uint64_t now = GetTickCount64();
    const uint32_t h = CallGetHuman(CallGetPlayer());
    if (!h) { if (now - g_hold.t0 > 5000) { LogLine("In hand: no player Human - dropped"); g_hold.phase = 0; } return; }
    uint32_t built = 0;
    const uint32_t ent = WeaponInSlot(h, g_hold.type, &built);
    switch (g_hold.phase) {
    case 1:
        if (ent && built == g_hold.settings) { g_hold.phase = 3; break; }
        LogLine("In hand: %s not built in the %s slot (slot holds %08X) - giving it first", g_hold.label, WeaponTypeName(g_hold.type), ent);
        DoInventory(true, g_hold.slot, 1);
        g_hold.phase = 2; g_hold.t0 = now;
        break;
    case 2:
        if (ent && built == g_hold.settings) { LogLine("In hand: built after %llu ms (entity %08X)", (unsigned long long)(now - g_hold.t0), ent); g_hold.phase = 3; }
        else if (now - g_hold.t0 > 4000) {
            LogLine("In hand: FAIL - after 4 s the %s slot still holds %08X built from %08X, not this item. Try +Rebuild, then In hand again.",
                    WeaponTypeName(g_hold.type), ent, built);
            g_hold.phase = 0;
        }
        break;
    case 3: {
        g_hold.before = CallGetSelected(h);
        const bool ok = CallSelectType(h, g_hold.type);
        LogLine("In hand: select %s (sub_16A1000 type %d, force)%s", WeaponTypeName(g_hold.type), g_hold.type, ok ? "" : "  -> EXCEPTION");
        g_hold.phase = ok ? 4 : 0; g_hold.t0 = now;
        break;
    }
    case 4:
        if (now - g_hold.t0 < 1000) break;
        {
            const int sel = CallGetSelected(h), want = SelectedFor(g_hold.type);
            LogLine("In hand: %s - selected weapon %d -> %d (wanted %d)", sel == want ? "PASS" : "FAIL", g_hold.before, sel, want);
        }
        g_hold.phase = 0;
        break;
    }
}

void RunReqInner(Op op, uint32_t data, int count) {
    switch (op) {
    case Op::Refresh: break;
    case Op::Add: DoInventory(true, data, count); break;
    case Op::Remove: DoInventory(false, data, count); break;
    case Op::UnlockAll: DoUnlock(0); break;
    case Op::UnlockOne: DoUnlock(data); break;
    case Op::Rebuild: DoRebuild(); break;
    case Op::AddRebuild: DoInventory(true, data, count); DoRebuild(); break;
    case Op::Hold: DoHold(data); return;   // the job refreshes nothing until it ends
    }
    DoRefresh();
}
void RunReq(Op op, uint32_t data, int count) {
    __try { RunReqInner(op, data, count); }
    __except (EXCEPTION_EXECUTE_HANDLER) { LogLine("exception 0x%08X in the game-thread action (op %d) - action dropped", GetExceptionCode(), (int)op); }
}

bool PopReq(Req& r) {
    std::unique_lock<std::mutex> l(g_mx, std::try_to_lock);
    if (!l.owns_lock() || g_reqs.empty()) return false;
    r = g_reqs.front(); g_reqs.pop_front();
    return true;
}

void (*g_tickHook)(uint64_t) = nullptr;   // standalone: hs_chars::Tick, at most every 10 ms (the co-op tick calls it itself)
uint64_t g_lastHookUs = 0;
void __cdecl Pump() {
    InterlockedIncrement(&g_ticks);
    Req r{Op::Refresh, 0, 0};
    if (PopReq(r)) RunReq(r.op, r.data, r.count);
    TickHold();
    if (g_tickHook) {
        const uint64_t now = GetTickCount64() * 1000ull;
        if (now - g_lastHookUs >= 10000ull) { g_lastHookUs = now; g_tickHook(now); }
    }
}

// mov ecx,[esi+108h] is replayed, then back to 0x016FAAD3.
__declspec(naked) void PumpDetour() {
    __asm {
        pushad
        pushfd
        call Pump
        popfd
        popad
        mov ecx, [esi + 108h]
        jmp dword ptr [g_back]
    }
}

// Chained: another mod (AC4Weapons, AC4BFCommunityPatches Cheats) already jumps out of 0x016FAACD to its own stub, which
// replays mov ecx,[esi+108h] and returns to 0x016FAAD3. We run first, then jump to that stub.
uintptr_t g_chain = 0;
__declspec(naked) void PumpChainDetour() {
    __asm {
        pushad
        pushfd
        call Pump
        popfd
        popad
        jmp dword ptr [g_chain]
    }
}

constexpr uintptr_t kSite = 0x016FAACD;
const uint8_t kExpect[6] = {0x8B, 0x8E, 0x08, 0x01, 0x00, 0x00};
bool WriteJump(uintptr_t to) {
    DWORD old;
    if (!VirtualProtect((void*)kSite, 6, PAGE_EXECUTE_READWRITE, &old)) return false;
    uint8_t* p = (uint8_t*)kSite;
    p[0] = 0xE9; *(int32_t*)(p + 1) = (int32_t)(to - (kSite + 5)); p[5] = 0x90;
    VirtualProtect((void*)kSite, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)kSite, 6);
    return true;
}
const char* OwnerOf(uintptr_t va, char* buf, size_t cap) {
    HMODULE m = nullptr; strncpy_s(buf, cap, "?", _TRUNCATE);
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)va, &m) && m) {
        char path[MAX_PATH]; GetModuleFileNameA(m, path, sizeof path);
        const char* leaf = strrchr(path, '\\'); strncpy_s(buf, cap, leaf ? leaf + 1 : path, _TRUNCATE);
    }
    return buf;
}
// 1 installed (own or chained), 0 not yet (original bytes), -1 refused (unknown bytes)
int TryPump(bool takeOriginal) {
    const uint8_t* p = (const uint8_t*)kSite;
    if (memcmp(p, kExpect, 6) == 0) {
        if (!takeOriginal) return 0;
        g_back = kSite + 6;
        if (!WriteJump((uintptr_t)&PumpDetour)) return -1;
        LogLine("pump installed at 0x016FAACD (Human update, game thread)");
        return 1;
    }
    if (p[0] == 0xE9 && p[5] == 0x90) {
        const uintptr_t dest = kSite + 5 + *(const int32_t*)(p + 1);
        char who[MAX_PATH];
        OwnerOf(dest, who, sizeof who);
        if (dest == (uintptr_t)&PumpDetour || dest == (uintptr_t)&PumpChainDetour) return 1;
        g_chain = dest;
        if (!WriteJump((uintptr_t)&PumpChainDetour)) return -1;
        LogLine("pump chained at 0x016FAACD: our pump, then the jump that was there (%08X in %s)", (unsigned)dest, who);
        return 1;
    }
    LogLine("pump site 0x016FAACD holds %02X %02X %02X %02X %02X %02X (not the game's bytes, not a jmp+nop) - actions disabled", p[0], p[1], p[2], p[3], p[4], p[5]);
    return -1;
}
DWORD WINAPI PumpInstallThread(LPVOID) {
    // AC4Weapons (plugins load in name order, so after us) retries its own patch of this site every 100 ms for 60 s and
    // gives up when the bytes are not the game's. Let it go first: wait up to 5 s for a jmp to appear, then chain onto it;
    // no other mod there by then -> patch the original bytes. No Human updates this early (no save loaded yet).
    int r = 0;
    for (int i = 0; i < 50 && r == 0; ++i) { r = TryPump(false); if (r == 0) Sleep(100); }
    if (r == 0) r = TryPump(true);
    g_pump = r == 1;
    return 0;
}

}  // namespace

// ---------------------------------------------------------------- public
void LogLine(const char* fmt, ...) {
    char b[512];
    va_list a; va_start(a, fmt); _vsnprintf_s(b, _TRUNCATE, fmt, a); va_end(a);
    SYSTEMTIME t; GetLocalTime(&t);
    char line[560]; _snprintf_s(line, _TRUNCATE, "%02d:%02d:%02d %s", t.wHour, t.wMinute, t.wSecond, b);
    {
        std::lock_guard<std::mutex> l(g_mx);
        g_log.push_back(line);
        while (g_log.size() > 40) g_log.pop_front();
    }
    extern void HsFileLog(const char*);
    HsFileLog(line);
}

void UseHostPump() { g_hostPump = true; }
void PumpTick() { Pump(); }

bool InstallPump() {
    if (g_hostPump) {
        g_pump = true;
        LogLine("pump = co-op game tick (its 0x016FAACD detour calls PumpTick; no second patch)");
        return true;
    }
    CloseHandle(CreateThread(nullptr, 0, PumpInstallThread, nullptr, 0, nullptr));   // installs within ~5 s
    return true;
}
void SetTickHook(void (*fn)(uint64_t)) { g_tickHook = fn; }
bool PumpInstalled() { return g_pump; }
unsigned PumpTicks() { return (unsigned)g_ticks; }

void Request(Op op, uint32_t data, int count) {
    std::lock_guard<std::mutex> l(g_mx);
    if (g_reqs.size() < 64) g_reqs.push_back(Req{op, data, count});
}

AddResult LastAdd() { std::lock_guard<std::mutex> l(g_mx); return g_lastAdd; }
Snapshot GetSnapshot() { std::lock_guard<std::mutex> l(g_mx); return g_snap; }
std::vector<std::string> RecentLog() { std::lock_guard<std::mutex> l(g_mx); return std::vector<std::string>(g_log.begin(), g_log.end()); }

// WeaponType names exactly as the game's sub_1310D00 spells them (AC4BFSP 1.08).
const char* WeaponTypeName(int t) {
    static const char* const k[] = {"Unarmed", "Medium", "Machete(DLC)", "Heavy", "Long", "Musket", "Blunt", "Dual Wield",
        "Dual Wield", "Machete", "?", "Hidden Blade", "Medium Blunt", "Crossbow", "RightHolsterPistol", "Bow", "Throwing dagger",
        "Arrow", "Blowpipe", "BlowpipeNormalDart", "BlowpipeSleepDart", "BlowpipeBerserkDart", "Rock", "Gun", "AppleOfEden",
        "RopeDart", "LeftHolsterPistol", "Explosive", "LeftHandKnife", "SnitchDrum", "LeftUpHolsterPistol", "RightUpHolsterPistol",
        "?", "ShotGun"};
    return t >= 0 && t < (int)(sizeof k / sizeof k[0]) ? k[t] : "?";
}
// sub_1310B30: WeaponType -> AssassinSelectedWeapon (0 = none: that type cannot be selected into the hand).
int SelectedFor(int t) {
    switch (t) { case 1: return 2; case 2: return 4; case 3: return 3; case 4: return 5; case 5: return 7; case 6: return 8;
    case 7: case 8: return 9; case 9: return 10; case 13: return 6; case 32: return 11; }
    return 0;
}
bool HoldableType(int t) { return SelectedFor(t) != 0; }

const char* CategoryName(int cat) {
    switch (cat) {   // the values sub_15D6340 names (the rest are shown as numbers)
    case 2: return "Weapon";
    case 6: return "Upgrade";
    case 9: return "Collectible";
    case 0x26: return "Outfit";
    case 0x33: return "Ship";
    }
    return nullptr;
}

}  // namespace hs

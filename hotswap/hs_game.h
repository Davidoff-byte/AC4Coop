// AC4Hotswap - game side: item list, equip / remove / unlock, all run on the game thread.
// Every address is a VA in AC4BFSP.exe 1.08 (imagebase 0x400000, no ASLR). Evidence: hotswap/RE-NOTES.md.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace hs {

struct Item {
    uint32_t data = 0;       // row key = address of a game-owned Handle slot that points at the settings (see `src`)
    uint32_t repo = 0;       // InventoryItemData* when the item has a PPM +0x214 repository row, else 0
    const char* src = "";    // which game list the slot came from
    uint32_t settings = 0;   // InventoryItemSettings*
    uint64_t objId = 0;      // the settings' object id (its handle container +0xC / +0x10)
    int cat = -1, sub = -1;  // Categorization: Category (+0x18), SubCategory (+0x1C)
    int nameId = -1;         // ItemName UIString OasisLineID (+0x28)
    bool locked = false;     // settings +0x38 Locked
    bool available = false;  // data +0x11 Available
    bool hasBuilder = false; // outfit with an OutfitItemEntityBuilderMapping row (PPM +0x16C)
    std::string name;        // UTF-8, from the game's own localization (LocalizationManager sub_6B1270)
};

struct Snapshot {
    bool ok = false;
    char why[128] = {};
    uint32_t ppm = 0, player = 0;
    int currentOutfit = -1;  // PPM +0x1FC CurrentPlayerOutfit (OutfitType enum value)
    int skipped = 0;         // repository rows that failed the vtable check
    std::vector<Item> items;
    unsigned version = 0;
};

enum class Op { Refresh, Add, Remove, UnlockAll, UnlockOne, Rebuild, AddRebuild, Hold };

// Install the game-thread pump (jmp detour at the Human update site 0x016FAACD). Returns false if the site bytes differ.
bool InstallPump();
// Co-op build (hs_coop.cpp): call UseHostPump() before Hotswap_Init. InstallPump then patches nothing, and the co-op
// tick (its own detour at 0x016FAACD, v2 core/tick.cpp) calls PumpTick() on the game thread instead.
void UseHostPump();
void PumpTick();
void SetTickHook(void (*fn)(uint64_t nowUs));   // standalone: called from the pump (game thread), at most every 10 ms
bool PumpInstalled();
unsigned PumpTicks();

// Queue a request for the game thread (any thread). `data` = Item::data for Add/Remove/UnlockOne.
void Request(Op op, uint32_t data = 0, int count = 1);

// Copy of the latest snapshot (any thread).
Snapshot GetSnapshot();

// Recent action lines for the panel (any thread).
std::vector<std::string> RecentLog();
void LogLine(const char* fmt, ...);

const char* CategoryName(int cat);
const char* WeaponTypeName(int weaponType);   // sub_1310D00 spelling; weapons' SubCategory is their WeaponType
int SelectedFor(int weaponType);              // sub_1310B30; 0 = cannot be put in hand by the select call
bool HoldableType(int weaponType);

// The latest Equip/give or Remove the game thread ran (any thread): seq counts them; called = an owner resolved and the
// game call was made; ok = it returned without an exception. player = the entity the owner resolved to.
struct AddResult { unsigned seq = 0; bool called = false, ok = false; uint32_t player = 0; char label[200] = {}; };
AddResult LastAdd();

}  // namespace hs

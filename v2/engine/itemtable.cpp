// engine/itemtable (itemtable.h): pure reads of the handle table and the repository; one reference of our own.
#include "itemtable.h"
#include "puppet.h"
#include "gear.h"
#include "../core/log.h"
#include "../core/mem.h"

#include <initializer_list>

namespace v2::engine::itemtable {
namespace {

constexpr uintptr_t kHandleMgr = 0x04DD5FA0;     // HandleManager static (scimitar/HandleManager.h)
constexpr uint32_t  kEssVt = 0x02729190, kRepoVt = 0x0271CF3C;
constexpr uint32_t  kPerTick = 16000;            // entries read per Find() call
constexpr int       kChunk = 512;                // entries per block read

int      g_state = 0;                            // 0 walking, 1 found, 2 walked without a hit
uint32_t g_page = 0, g_index = 0, g_walked = 0, g_pages = 0, g_idleTicks = 0;
uint64_t g_essId = 0;

uint64_t IdOf(uint32_t hc) {
    return hc ? ((uint64_t)mem::ReadOr<uint32_t>(hc + 0x10, 0) << 32) | mem::ReadOr<uint32_t>(hc + 0xC, 0) : 0;
}

// The ESS object through our own reference, its vtable and embedded repository vtable checked; 0 when gone.
constexpr uintptr_t kEssGlobal = 0x04E3C820;   // sub_12FA080 0x012FA15B: mov edi, [0x04E3C820]; lea eax, [edi+50h] -> sub_1C1CF70
bool g_direct = false;
uint32_t EssDirect() {
    const uint32_t o = mem::ReadOr<uint32_t>(kEssGlobal, 0);
    return o && mem::ReadOr<uint32_t>(o, 0) == kEssVt && mem::ReadOr<uint32_t>(o + 0x3C, 0) == kRepoVt ? o : 0;
}

uint32_t Ess() {
    if (g_direct) return EssDirect();
    if (!g_essId) return 0;
    void* const* f = puppet::HeldResource(g_essId, kEssVt, false);
    const uint32_t o = f ? (uint32_t)(uintptr_t)mem::HandleObject(*f) : 0;
    return o && mem::ReadOr<uint32_t>(o + 0x3C, 0) == kRepoVt ? o : 0;
}

#pragma pack(push, 1)
struct Entry { uint32_t obj, soft, flags; uint64_t id; };
#pragma pack(pop)
static_assert(sizeof(Entry) == 20, "the engine's handle table entry is 20 bytes (sub_A0BBF0)");

void Walk() {
    uint32_t pages = 0; uint16_t np = 0;
    if (!mem::Read(kHandleMgr + 0x98, &pages) || !pages || !mem::Read(kHandleMgr + 0x9E, &np) || np > 4096) return;
    g_pages = np;
    uint32_t budget = kPerTick;
    while (budget && g_page < np) {
        uint32_t desc[3] = {};
        if (!mem::Read((const void*)(uintptr_t)(pages + 12u * g_page), desc, sizeof(desc)) || !desc[0] || desc[1] > 0x100000) {
            ++g_page; g_index = 0; continue;
        }
        if (g_index >= desc[1]) { ++g_page; g_index = 0; continue; }
        Entry buf[kChunk];
        const uint32_t n = desc[1] - g_index < (uint32_t)kChunk ? desc[1] - g_index : (uint32_t)kChunk;
        if (!mem::Read((const void*)(uintptr_t)(desc[0] + 20u * g_index), buf, 20u * n)) { ++g_page; g_index = 0; continue; }
        for (uint32_t i = 0; i < n; ++i) {
            const Entry& e = buf[i];
            if (!e.obj || !(e.flags & 0x80000000u)) continue;
            if (mem::ReadOr<uint32_t>(e.obj, 0) != kEssVt || mem::ReadOr<uint32_t>(e.obj + 0x3C, 0) != kRepoVt) continue;
            g_essId = e.id; g_state = 1;
            (void)puppet::HeldResource(g_essId, kEssVt, false);   // our reference; usable from the next tick
            LOGI("[ItemTable] EconomicSystemSettings %08X id %016llX (page %u entry %u, %u entries walked); entities %u, player weapons %u\n",
                 e.obj, (unsigned long long)e.id, g_page, g_index + i, g_walked + i,
                 mem::ReadOr<uint16_t>(e.obj + 0x4E, 0), mem::ReadOr<uint16_t>(e.obj + 0x56, 0));
            return;
        }
        g_index += n; g_walked += n; budget = budget > n ? budget - n : 0;
    }
    if (g_page >= np) {
        g_state = 2;
        LOGI("[ItemTable] handle table walked (%u pages, %u entries): no EconomicSystemSettings (vt %08X with repository vt %08X at +0x3C)\n",
             np, g_walked, kEssVt, kRepoVt);
    }
}

// The entity of an InventoryItemSettingsEntity: HandleEntity (+8) when loaded, else RefEntity (+4).
void* EntityOf(uint32_t ise) {
    for (uint32_t off : {8u, 4u}) {
        const uint32_t hc = mem::ReadOr<uint32_t>(ise + off, 0);
        if (void* o = hc ? mem::HandleObject((const void*)(uintptr_t)hc) : nullptr) return o;
    }
    return nullptr;
}

}  // namespace

bool Find() {
    if (g_direct) {
        if (EssDirect()) return true;
        LOGW("[ItemTable] [0x04E3C820] no longer an EconomicSystemSettings: looking again\n");
        g_direct = false; g_state = 0;
    }
    if (const uint32_t o = EssDirect()) {
        g_direct = true; g_state = 1;
        LOGI("[ItemTable] EconomicSystemSettings %08X from [0x04E3C820] (sub_12FA080); entities %u, player weapons %u\n", o,
             mem::ReadOr<uint16_t>(o + 0x4E, 0), mem::ReadOr<uint16_t>(o + 0x56, 0));
        return true;
    }
    if (g_state == 1) {
        if (Ess()) return true;
        if (++g_idleTicks < 30) return false;            // the reference is usable from the next tick
        LOGW("[ItemTable] EconomicSystemSettings %016llX no longer readable: walking again\n", (unsigned long long)g_essId);
        g_state = 0; g_essId = 0;
    }
    if (g_state == 2) {
        if (++g_idleTicks < 900) return false;           // ~30 s at 30 Hz, then once more (a world load may add it)
        g_state = 0;
    }
    if (g_state == 0 && g_page == 0 && g_index == 0) g_walked = 0;
    g_idleTicks = 0;
    Walk();
    if (g_state != 0) { g_page = 0; g_index = 0; }
    return false;
}

void* TemplateOf(uint64_t itemId, bool* inTable) {
    if (inTable) *inTable = false;
    const uint32_t ess = itemId ? Ess() : 0;
    if (!ess) return nullptr;
    // PlayerWeapons first (+0x50 / +0x56), then every entity (+0x48 / +0x4E)
    for (uint32_t arrOff : {0x50u, 0x48u}) {
        const uint32_t arr = mem::ReadOr<uint32_t>(ess + arrOff, 0);
        const uint16_t n = mem::ReadOr<uint16_t>(ess + arrOff + 6, 0);
        if (!arr || n > 4096) continue;
        for (uint16_t i = 0; i < n; ++i) {
            const uint32_t ise = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
            if (!ise || IdOf(mem::ReadOr<uint32_t>(ise, 0)) != itemId) continue;
            if (inTable) *inTable = true;
            return EntityOf(ise);
        }
    }
    return nullptr;
}

uint64_t OtherLoadedWeapon(int type, uint64_t exclude) {
    const uint32_t ess = Ess();
    if (!ess) return 0;
    const uint32_t arr = mem::ReadOr<uint32_t>(ess + 0x50, 0);
    const uint16_t n = mem::ReadOr<uint16_t>(ess + 0x56, 0);
    if (!arr || n > 4096) return 0;
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t ise = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
        const uint64_t id = ise ? IdOf(mem::ReadOr<uint32_t>(ise, 0)) : 0;
        if (!id || id == exclude) continue;
        void* ent = EntityOf(ise);
        if (ent && gear::WeaponTypeOfEntity(ent) == type) return id;
    }
    return 0;
}

uint64_t LoadIdOf(uint64_t itemId, bool* alwaysLoaded) {
    if (alwaysLoaded) *alwaysLoaded = false;
    const uint32_t ess = itemId ? Ess() : 0;
    if (!ess) return 0;
    for (uint32_t arrOff : {0x50u, 0x48u}) {
        const uint32_t arr = mem::ReadOr<uint32_t>(ess + arrOff, 0);
        const uint16_t n = mem::ReadOr<uint16_t>(ess + arrOff + 6, 0);
        if (!arr || n > 4096) continue;
        for (uint16_t i = 0; i < n; ++i) {
            const uint32_t ise = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
            if (!ise || IdOf(mem::ReadOr<uint32_t>(ise, 0)) != itemId) continue;
            const bool al = mem::ReadOr<uint8_t>(ise + 0xC, 0) != 0;   // sub_1B04B30: AlwaysLoaded ? RefEntity (+4) : HandleEntity (+8)
            if (alwaysLoaded) *alwaysLoaded = al;
            const uint64_t pick = IdOf(mem::ReadOr<uint32_t>(ise + (al ? 4u : 8u), 0));
            if (pick) return pick;
            // b43ca37 guest at sea: the picked handle had id 0 for an item whose pick the host read non-zero; the other handle of
            // the same entity record (+8 / +4) is used then (UNVERIFIED that it names the same template)
            const uint64_t other = IdOf(mem::ReadOr<uint32_t>(ise + (al ? 8u : 4u), 0));
            if (other && alwaysLoaded) *alwaysLoaded = !al;
            return other;
        }
    }
    return 0;
}

int AllItems(ListItem* out, int cap, int* total) {
    if (total) *total = 0;
    const uint32_t ess = Ess();
    if (!ess || !out || cap <= 0) return 0;
    const uint32_t arr = mem::ReadOr<uint32_t>(ess + 0x40, 0);
    const uint16_t n = mem::ReadOr<uint16_t>(ess + 0x46, 0);
    if (!arr || n > 8192) return 0;
    if (total) *total = n;
    int k = 0;
    for (uint16_t i = 0; i < n && k < cap; ++i) {
        const uint32_t hc = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
        if (!hc) continue;
        ListItem& t = out[k++];
        t.id = IdOf(hc);
        const uintptr_t so = (uintptr_t)mem::HandleObject((const void*)(uintptr_t)hc);
        t.loaded = so != 0;
        t.category = so ? mem::ReadOr<uint32_t>(so + 0x18, 0) : 0;
        t.subCategory = so ? mem::ReadOr<uint32_t>(so + 0x1C, 0) : 0;
        t.itemName = so ? mem::ReadOr<uint32_t>(so + 0x28, 0) : 0;
        t.locked = so ? mem::ReadOr<uint8_t>(so + 0x38, 0) : 0;
        t.initialLocked = so ? mem::ReadOr<uint8_t>(so + 0x3D, 0) : 0;
    }
    return k;
}

const uint32_t* ListSlot(uint64_t id) {
    const uint32_t ess = Ess();
    if (!ess || !id) return nullptr;
    const uint32_t arr = mem::ReadOr<uint32_t>(ess + 0x40, 0);
    const uint16_t n = mem::ReadOr<uint16_t>(ess + 0x46, 0);
    if (!arr || n > 8192) return nullptr;
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t hc = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
        if (hc && IdOf(hc) == id) return (const uint32_t*)(uintptr_t)(arr + 4u * i);
    }
    return nullptr;
}

int PlayerWeaponEntries(ToolEntry* out, int cap, ProgressionStats* ps) {
    const uint32_t ess = Ess();
    if (!ess || !out || cap <= 0) return 0;
    const uint32_t arr = mem::ReadOr<uint32_t>(ess + 0x50, 0);
    const uint16_t n = mem::ReadOr<uint16_t>(ess + 0x56, 0);
    if (!arr || n > 4096) return 0;
    const uint32_t mgr = mem::ReadOr<uint32_t>(0x04DEEDDCu, 0);
    const uint32_t darr = mgr ? mem::ReadOr<uint32_t>(mgr + 0x218, 0) : 0;   // sub_13B0AA0: this = mgr + 0x214, array this + 4
    const uint16_t dn = mgr ? mem::ReadOr<uint16_t>(mgr + 0x21E, 0) : 0;     // u16 count at this + 10
    const uint32_t carr = mgr ? mem::ReadOr<uint32_t>(mgr + 0x20C, 0) : 0;   // sub_1B3EB40: this = mgr + 0x208 (0x01B09E7B)
    const uint16_t cn = mgr ? mem::ReadOr<uint16_t>(mgr + 0x212, 0) : 0;
    if (ps) { ps->mgr = mgr; ps->list = darr; ps->count = dn; ps->catList = carr; ps->catCount = cn; }
    int k = 0;
    for (uint16_t i = 0; i < n && k < cap; ++i) {
        const uint32_t ise = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
        if (!ise) continue;
        ToolEntry& t = out[k++];
        t.settings = mem::ReadOr<uint32_t>(ise, 0);
        t.id = t.settings ? IdOf(t.settings) : 0;
        t.ent = EntityOf(ise);
        t.type = t.ent ? gear::WeaponTypeOfEntity(t.ent) : -1;
        t.data = 0; t.isNew = 0; t.available = 0;
        if (darr && dn < 8192 && t.settings) {
            for (uint16_t j = 0; j < dn; ++j) {
                const uint32_t d = mem::ReadOr<uint32_t>(darr + 4u * j, 0);
                if (d && mem::ReadOr<uint32_t>(d + 4, 0) == t.settings) { t.data = d; break; }
            }
        }
        if (t.data) { t.isNew = mem::ReadOr<uint8_t>(t.data + 0x10, 0); t.available = mem::ReadOr<uint8_t>(t.data + 0x11, 0); }
        else { t.isNew = 1; t.available = 1; }   // sub_116CC80's default
        const uintptr_t so = t.settings ? (uintptr_t)mem::HandleObject((const void*)(uintptr_t)t.settings) : 0;
        t.settingsLoaded = so != 0;
        t.category = so ? mem::ReadOr<uint32_t>(so + 0x18, 0) : 0;
        t.subCategory = so ? mem::ReadOr<uint32_t>(so + 0x1C, 0) : 0;
        t.itemName = so ? mem::ReadOr<uint32_t>(so + 0x28, 0) : 0;
        t.locked = so ? mem::ReadOr<uint8_t>(so + 0x38, 0) : 0;
        t.storeInInventory = so ? mem::ReadOr<uint8_t>(so + 0x3C, 0) : 0;
        t.initialLocked = so ? mem::ReadOr<uint8_t>(so + 0x3D, 0) : 0;
        t.catAvail = -1;
        if (so && carr && cn < 4096) {
            for (uint16_t j = 0; j < cn; ++j) {
                const uint32_t c = mem::ReadOr<uint32_t>(carr + 4u * j, 0);
                if (c && mem::ReadOr<uint32_t>(c + 8, 0) == t.category && mem::ReadOr<uint32_t>(c + 0xC, 0) == t.subCategory) {
                    t.catAvail = mem::ReadOr<uint8_t>(c + 0x18, 0); break;
                }
            }
        }
    }
    return k;
}

uint32_t LoadedWeaponVt() {
    const uint32_t ess = Ess();
    if (!ess) return 0;
    const uint32_t arr = mem::ReadOr<uint32_t>(ess + 0x50, 0);
    const uint16_t n = mem::ReadOr<uint16_t>(ess + 0x56, 0);
    if (!arr || n > 4096) return 0;
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t ise = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
        if (void* o = ise ? EntityOf(ise) : nullptr) return mem::ReadOr<uint32_t>((uintptr_t)o, 0);
    }
    return 0;
}

uint64_t OtherUnloadedWeapon(uint64_t exclude) {
    const uint32_t ess = Ess();
    if (!ess) return 0;
    const uint32_t arr = mem::ReadOr<uint32_t>(ess + 0x50, 0);
    const uint16_t n = mem::ReadOr<uint16_t>(ess + 0x56, 0);
    if (!arr || n > 4096) return 0;
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t ise = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
        const uint64_t id = ise ? IdOf(mem::ReadOr<uint32_t>(ise, 0)) : 0;
        if (!id || id == exclude || EntityOf(ise)) continue;
        const bool al = mem::ReadOr<uint8_t>(ise + 0xC, 0) != 0;
        if (IdOf(mem::ReadOr<uint32_t>(ise + (al ? 4u : 8u), 0))) return id;   // has an entity id the game's build would load
    }
    return 0;
}

Stats Get() {
    const uint32_t ess = g_state == 1 ? Ess() : 0;
    return { g_state, g_walked, g_pages, ess ? mem::ReadOr<uint16_t>(ess + 0x4E, 0) : 0u,
             ess ? mem::ReadOr<uint16_t>(ess + 0x56, 0) : 0u, g_essId };
}

}  // namespace v2::engine::itemtable

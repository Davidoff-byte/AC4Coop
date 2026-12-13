// engine/shiplook (shiplook.h). Addresses: docs/v2/design/ghost-appearance.md "Map".
#include "shiplook.h"
#include "scimitar/DuplicationManager.h"
#include "scimitar/RowSelector.h"
#include "../core/mem.h"

#include <cstring>

namespace v2::engine::shiplook {
namespace {

constexpr uintptr_t kPsm = 0x04DEEDDCu;         // PlayerShipManager* (ctor sub_13089C0 stores it at 0x01308EE9)
constexpr uintptr_t kTagRegistry = 0x02AC2704u; // GroupTag registry* (sub_7220D0 stores it; sub_717C30 / sub_65BB20 read it)
constexpr uint32_t  kPsmSel = 0x438;            // the player ship's RowSelector (sub_1307850 -> sub_1305280 at 0x01307975)
constexpr uint32_t  kPsmTpl = 0x48C;            // the cached template handle container (sub_12F37D0: psm+0x484 struct +8)
constexpr uint32_t  kSelSize = 0x4C;            // RowSelector class info 0x027B0BD0 +0x18
// RowSelector +0x1C: Array<GroupTag*> {data, u16 cap|flags, u16 count} (sub_7A3BD0 copies it with the GroupTag array type
// 0x02786178; sub_12CBF70 reads the count at +0x22). Cap bits 0x3FFF; 0x8000 = storage not owned (sub_59F9D0 skips it).
constexpr uint32_t  kTags = 0x1C, kTagsCap = 0x20, kTagsN = 0x22;
constexpr uint16_t  kNotOwned = 0x8000;

uintptr_t Psm() { return mem::ReadOr<uintptr_t>(kPsm, 0); }
// The registry, only once its key map exists (+0x18): sub_717C30 would build it (sub_717B80) on an empty one; that build
// stays the engine's own business.
uintptr_t Registry() {
    const uintptr_t reg = mem::ReadOr<uintptr_t>(kTagRegistry, 0);
    return reg && mem::ReadOr<uintptr_t>(reg + 0x18, 0) ? reg : 0;
}

// sub_717C30 (thiscall registry, u32 key; retn 4): the registry's map (+0x18, built by sub_717B80 when empty) -> entry*.
uintptr_t Lookup(uintptr_t reg, uint32_t key) { return ((uintptr_t(__thiscall*)(uintptr_t, uint32_t))0x00717C30)(reg, key); }

int ReadKeys(uintptr_t sel, uint32_t* keys, int max, uintptr_t* ptrs) {
    uintptr_t data = 0; uint16_t n = 0;
    if (!sel || !mem::Read(sel + kTags, &data) || !mem::Read(sel + kTagsN, &n)) return -1;
    if (n > max) return -1;
    if (n && !mem::Readable((const void*)data, 4u * n)) return -1;
    for (int i = 0; i < n; ++i) {
        const uintptr_t e = mem::ReadOr<uintptr_t>(data + 4u * i, 0);
        if (!e || !mem::Read(e, &keys[i])) return -1;   // a GroupTag entry: +0 key (sub_717B80 maps it to the entry)
        if (ptrs) ptrs[i] = e;
    }
    return n;
}

}  // namespace

uint32_t Hash(const uint32_t* keys, int n) {
    uint32_t h = 0x811C9DC5u;
    for (int i = 0; i < n; ++i)
        for (int b = 0; b < 4; ++b) { h ^= (keys[i] >> (8 * b)) & 0xFFu; h *= 0x01000193u; }
    return h;
}

int SelectorKeys(uintptr_t rs, uint32_t* keys, int max) { return ReadKeys(rs, keys, max, nullptr); }

Own OwnSelection() {
    Own o;
    const uintptr_t psm = Psm(), reg = Registry();
    if (!psm || !reg || mem::Vtable((const void*)psm) != 0x026AF650u) return o;   // PlayerShipManager vt (ctor 0x013089DD)
    const uintptr_t sel = psm + kPsmSel;
    uintptr_t ptrs[kMaxKeys] = {};
    o.n = ReadKeys(sel, o.keys, kMaxKeys, ptrs);
    if (o.n < 0) { o.n = -1; return o; }
    for (int i = 0; i < o.n; ++i) if (Lookup(reg, o.keys[i]) != ptrs[i]) ++o.bad;
    if (const uintptr_t hc = mem::ReadOr<uintptr_t>(psm + kPsmTpl, 0)) {
        const uint32_t lo = mem::ReadOr<uint32_t>(hc + 0xC, 0), hi = mem::ReadOr<uint32_t>(hc + 0x10, 0);   // object id (sub_1B0AC30)
        o.tplId = ((uint64_t)hi << 32) | lo;
    }
    o.extra[0] = mem::ReadOr<uint16_t>(sel + 0x0E, 0xFFFF);                    // +0x8 array count (sub_7A3BD0: this+7 words)
    o.extra[1] = mem::ReadOr<uint16_t>(sel + 0x1A, 0xFFFF);                    // +0x14 array count (this+13 words)
    const uintptr_t h10 = mem::ReadOr<uintptr_t>(sel + 0x10, 0);
    o.extra[2] = h10 ? (mem::HandleObject((const void*)h10) ? 1 : 0) : -1;     // +0x10 handle container: an object?
    return o;
}

uintptr_t MakeSelector(const uint32_t* keys, int n, int* missed) {
    *missed = 0;
    const uintptr_t psm = Psm();
    if (!psm || mem::Vtable((const void*)psm) != 0x026AF650u) return 0;
    return MakeSelectorFrom(psm + kPsmSel, keys, n, missed);
}

uintptr_t MakeSelectorFrom(uintptr_t src, const uint32_t* keys, int n, int* missed) { return MakeSelectorWith(src, 0, keys, n, missed); }

uintptr_t MakeSelectorWith(uintptr_t src, uintptr_t builder, const uint32_t* keys, int n, int* missed) {
    *missed = 0;
    const uintptr_t reg = Registry();
    if (!src || !reg || n < 0 || n > kMaxKeys) return 0;
    alignas(16) uint8_t tmp[kSelSize];
    if (!mem::Read((const void*)src, tmp, sizeof(tmp))) return 0;
    uintptr_t ents[kMaxKeys] = {};
    for (int i = 0; i < n; ++i) if (!(ents[i] = Lookup(reg, keys[i]))) ++*missed;
    if (*missed) return 0;   // a key unknown here: no selector (the ghost builds as before), never a partial look
    // Our own selector's bytes with the +0x1C header pointed at the partner's entries (storage not owned). sub_7A3BD0 reads
    // the source only: +0x1C through the GroupTag array type's copy, +0/+4, +8, +0x10 (a new reference), +0x14; inside a
    // duplication scope it records (source, copy) for remapping (sub_A2B630). The stack copy is never released.
    const uintptr_t data = (uintptr_t)ents;
    const uint16_t cap = (uint16_t)(kNotOwned | (n ? n : 1)), cnt = (uint16_t)n;
    memcpy(tmp + kTags, &data, 4); memcpy(tmp + kTagsCap, &cap, 2); memcpy(tmp + kTagsN, &cnt, 2);
    // [Coop] ShipLook: +0x10 is the selector's builder handle container (sub_7A3BD0 copies it with a new reference,
    // sub_A2B760(dup+0x10, src+0x10); sub_46D8E0 builds from params+0x4C = the params' selector +0x3C, its +0x10)
    if (builder) memcpy(tmp + 0x10, &builder, 4);
    // the engine's own player step (0x01309651..0x01309669): Begin(1,0), Duplicate(src, 0, 0), End
    DuplicationManager::Begin(1, 0);
    RowSelector* rs = reinterpret_cast<RowSelector*>(tmp)->Duplicate(0, 0);
    DuplicationManager::End();
    if (!rs || !mem::Readable(rs, kSelSize)) return 0;
    return (uintptr_t)rs;
}

void SetSelector(uintptr_t params, uintptr_t rs) {
    ((void(__thiscall*)(uintptr_t, uintptr_t))0x00872BF0)(params, rs);   // mov [ecx+14h], arg; retn 4
}

}  // namespace v2::engine::shiplook

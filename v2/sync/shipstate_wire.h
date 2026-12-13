#pragma once
// Wire forms of the ship-state records (sync/ships; docs/v2/design/ship-sync.md). Pure code (header only), unit-tested in
// v2/tests/test_shipstate_wire.cpp.
//
// kShipLook (host -> guests, [Coop] ShipLook): which template and row selection the host's engine built this AI ship from,
//   read at the SpawningParams build sub_46D8E0 (spawnlib DetBuildParams):
//   fmt u8 (1) | template object id u64 (params+0x88 handle container +0xC) | selector builder id u64 (RowSelector
//   params+0x3C, its +0x10 handle = the builder sub_46D8E0 builds from, params+0x4C) | n u8 | group-tag keys u32 x n (n <= 52)
//   = 18 + 4n <= 226 B.
// kShipDamage (host -> guests, [Coop] ShipDamage): the WatercraftDestruction stage of every element of the ship, in the
//   order the engine's own save walks them (ActionShipDamageState sub_199E100): fmt u8 (1) | sig u32 (element layout
//   signature) | n u8 | stages, two per byte (low nibble first; 0..14 a stage, 15 = element without a destruction object)
//   = 6 + ceil(n/2) <= 134 B.
// kShipGone reason (event, [Coop] ShipReentry): len 0 = the ship is gone (as before); len 1, data[0] = 1 = it left the
//   sync radius but still sails on the host (the guest may keep its hull for the same NetId).
#include "kinds.h"
#include "../net/codec.h"

#include <cstring>

namespace v2::shipwire {

constexpr int     kMaxKeys = 52;
constexpr int     kMaxElems = 255;
constexpr uint8_t kNoStage = 15;
constexpr uint8_t kGoneRange = 1;

struct Look {
    uint64_t tplId = 0, selId = 0;
    int      n = 0;
    uint32_t keys[kMaxKeys] = {};
};

struct Damage {
    uint32_t sig = 0;
    int      n = 0;
    uint8_t  stage[kMaxElems] = {};   // 0..14, kNoStage
};

inline bool LookEqual(const Look& a, const Look& b) {
    if (a.tplId != b.tplId || a.selId != b.selId || a.n != b.n) return false;
    for (int i = 0; i < a.n; ++i) if (a.keys[i] != b.keys[i]) return false;
    return true;
}

inline bool EncodeLook(const Look& l, net::Record& r) {
    if (l.n < 0 || l.n > kMaxKeys) return false;
    net::Writer w(r.data, sizeof(r.data));
    w.U8(1); w.U64(l.tplId); w.U64(l.selId); w.U8((uint8_t)l.n);
    for (int i = 0; i < l.n; ++i) w.U32(l.keys[i]);
    r.kind = wire::kShipLook; r.mask = 0; r.len = (uint8_t)w.size();
    return true;
}

inline bool DecodeLook(const net::Record& r, Look& l) {
    l = Look{};
    if (r.kind != wire::kShipLook || r.len < 18) return false;
    net::Reader rd(r.data, r.len);
    if (rd.U8() != 1) return false;
    l.tplId = rd.U64(); l.selId = rd.U64();
    const uint8_t n = rd.U8();
    if (n > kMaxKeys || r.len != 18 + 4 * n) return false;
    l.n = n;
    for (int i = 0; i < n; ++i) l.keys[i] = rd.U32();
    return rd.ok();
}

inline bool EncodeDamage(const Damage& d, net::Record& r) {
    if (d.n < 0 || d.n > kMaxElems) return false;
    net::Writer w(r.data, sizeof(r.data));
    w.U8(1); w.U32(d.sig); w.U8((uint8_t)d.n);
    for (int i = 0; i < d.n; i += 2) {
        const uint8_t lo = d.stage[i] > kNoStage ? kNoStage : d.stage[i];
        const uint8_t hi = i + 1 < d.n ? (d.stage[i + 1] > kNoStage ? kNoStage : d.stage[i + 1]) : 0;
        w.U8((uint8_t)(lo | (hi << 4)));
    }
    r.kind = wire::kShipDamage; r.mask = 0; r.len = (uint8_t)w.size();
    return true;
}

inline bool DecodeDamage(const net::Record& r, Damage& d) {
    d = Damage{};
    if (r.kind != wire::kShipDamage || r.len < 6) return false;
    net::Reader rd(r.data, r.len);
    if (rd.U8() != 1) return false;
    d.sig = rd.U32();
    const uint8_t n = rd.U8();
    if (r.len != 6 + (n + 1) / 2) return false;
    d.n = n;
    for (int i = 0; i < n; i += 2) {
        const uint8_t b = rd.U8();
        d.stage[i] = b & 0x0F;
        if (i + 1 < n) d.stage[i + 1] = (uint8_t)(b >> 4);
    }
    return rd.ok();
}

// Element layout signature: FNV-1a over (component vtable, has destruction) per element, in walk order. Two hulls with the
// same signature have the same element classes in the same order, so stage i means the same part on both.
inline uint32_t SigStep(uint32_t h, uint32_t vt, bool hasDestr) {
    const uint32_t v[2] = { vt, hasDestr ? 1u : 0u };
    for (uint32_t x : v) for (int b = 0; b < 4; ++b) { h ^= (x >> (8 * b)) & 0xFFu; h *= 0x01000193u; }
    return h;
}
constexpr uint32_t kSigSeed = 0x811C9DC5u;

// The guest's plan: which indices differ (stage to write), given its own read. -1: the layouts differ (nothing written).
inline int DamageDiff(const Damage& host, const Damage& local, int* idx, int cap) {
    if (host.n != local.n || host.sig != local.sig) return -1;
    int k = 0;
    for (int i = 0; i < host.n; ++i) {
        if (host.stage[i] == kNoStage || local.stage[i] == kNoStage || host.stage[i] == local.stage[i]) continue;
        if (k < cap) idx[k] = i;
        ++k;
    }
    return k;
}

}  // namespace v2::shipwire

#pragma once
// Wire form of the kTravel event (sync/travel; docs/v2/design/travel-together.md). Pure code (header only), unit-tested in
// v2/tests/test_travel_wire.cpp.
// ReferenceEntity id u64 | TargetWorld id u64 | seq u32 | flags u8 (1 map, 2 script, 4 other) | name len u8 | name (ASCII,
// <= 40 B) = 22 + n <= 62 B (kMaxEventPayload 64).
#include "kinds.h"
#include "../net/codec.h"

#include <cstring>

namespace v2::travelwire {

constexpr size_t kNameMax = 40;

struct Travel {
    uint64_t refId = 0, worldId = 0;
    uint32_t seq = 0;
    uint8_t  flags = 0;
    char     name[kNameMax + 1] = {};
};

inline void Encode(const Travel& t, net::Event& ev) {
    ev.type = wire::kTravel; ev.netId = 0;
    net::Writer w(ev.data, sizeof(ev.data));
    w.U64(t.refId); w.U64(t.worldId); w.U32(t.seq); w.U8(t.flags);
    const size_t n = strnlen(t.name, kNameMax);
    w.U8((uint8_t)n);
    for (size_t i = 0; i < n; ++i) w.U8((uint8_t)t.name[i]);
    ev.len = (uint8_t)w.size();
}

inline bool Decode(const net::Event& ev, Travel& t) {
    t = Travel{};
    if (ev.type != wire::kTravel || ev.len < 22) return false;
    net::Reader r(ev.data, ev.len);
    t.refId = r.U64(); t.worldId = r.U64(); t.seq = r.U32(); t.flags = r.U8();
    const uint8_t n = r.U8();
    if (n > kNameMax || ev.len != 22 + n) return false;
    for (uint8_t i = 0; i < n; ++i) t.name[i] = (char)r.U8();
    return r.ok();
}

}  // namespace v2::travelwire

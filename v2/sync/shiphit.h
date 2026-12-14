#pragma once
// A ship hit on the wire (52 bytes): pos/dir/normal f32x3 each | collided u8 | ammo u8 | crewSide i8 | flags u8 | modifier
// f32 | damage f32 | volley u32. Shared by sync/peership (kPvpHit) and sync/ships (kNavalHit, kNavalAiHit).
#include "../sdk/naval.h"
#include "../net/codec.h"

namespace v2::shiphit {

inline void Write(net::Writer& w, const sdk::naval::pvp::Hit& h) {
    for (float f : h.pos) w.F32(f);
    for (float f : h.dir) w.F32(f);
    for (float f : h.normal) w.F32(f);
    w.U8(h.collided); w.U8(h.ammo); w.U8((uint8_t)h.crewSide); w.U8(h.flags); w.F32(h.modifier); w.F32(h.damage); w.U32(h.volley);
}

inline bool Read(net::Reader& r, sdk::naval::pvp::Hit& h) {
    for (float& f : h.pos) f = r.F32();
    for (float& f : h.dir) f = r.F32();
    for (float& f : h.normal) f = r.F32();
    h.collided = r.U8(); h.ammo = r.U8(); h.crewSide = (int8_t)r.U8(); h.flags = r.U8(); h.modifier = r.F32(); h.damage = r.F32();
    h.volley = r.U32();
    return r.ok();
}

}  // namespace v2::shiphit

#pragma once
// The kGuard STATE record (kinds.h), shared by sync/guards (host-owned guards) and sync/owned (owned guards, phase 3B):
//   pos f32x3 | quat f32x4 | hp u16 | maxHp u16 | dead u8 | stage u8 | alias u32 | channel u16 | layer i8 | ratio u16
//   [Coop] CrewDeck, a body standing on a ship (sync/deck): + ship kind u8 | ship id u32 | local pos f32x3 | local quat f32x4
#include "kinds.h"
#include "../engine/npc.h"
#include "../net/codec.h"

#include <cmath>

namespace v2::guardwire {

constexpr uint8_t kLen = 43;
constexpr uint8_t kLenDeck = kLen + 1 + 4 + 12 + 16;

struct Deck { uint8_t kind = 0; uint32_t id = 0; float lpos[3] = {}, lquat[4] = {}; };

inline void Encode(const engine::npc::Guard& g, net::Record& r, const Deck* deck = nullptr) {
    net::Writer w(r.data, sizeof(r.data));
    for (float f : g.pos) w.F32(f);
    for (float f : g.quat) w.F32(f);
    w.U16(g.hp); w.U16(g.maxHp); w.U8(g.dead); w.U8(g.stage);
    w.U32(g.alias); w.U16(g.channel); w.U8((uint8_t)g.layer);
    const float rr = g.ratio < 0 ? 0 : g.ratio > 1 ? 1 : g.ratio;
    w.U16((uint16_t)lroundf(rr * 65535.0f));
    if (deck && deck->kind) {
        w.U8(deck->kind); w.U32(deck->id);
        for (float f : deck->lpos) w.F32(f);
        for (float f : deck->lquat) w.F32(f);
    }
    r.kind = wire::kGuard; r.mask = 0; r.len = (uint8_t)w.size();
}

struct Rx { float pos[3], quat[4]; uint16_t hp, maxHp; uint8_t dead, stage; uint32_t alias; uint16_t channel; int8_t layer; float ratio; Deck deck; };

inline bool Decode(const net::Record& r, Rx& o) {
    if (r.kind != wire::kGuard || (r.len != kLen && r.len != kLenDeck)) return false;
    net::Reader rd(r.data, r.len);
    for (float& f : o.pos) f = rd.F32();
    for (float& f : o.quat) f = rd.F32();
    o.hp = rd.U16(); o.maxHp = rd.U16(); o.dead = rd.U8(); o.stage = rd.U8();
    o.alias = rd.U32(); o.channel = rd.U16(); o.layer = (int8_t)rd.U8(); o.ratio = rd.U16() / 65535.0f;
    o.deck = Deck{};
    if (r.len == kLenDeck) {
        o.deck.kind = rd.U8(); o.deck.id = rd.U32();
        for (float& f : o.deck.lpos) f = rd.F32();
        for (float& f : o.deck.lquat) f = rd.F32();
    }
    return rd.ok();
}

}  // namespace v2::guardwire

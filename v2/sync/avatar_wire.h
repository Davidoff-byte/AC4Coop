#pragma once
// Wire form of the avatar records (docs/v2/design/phase2-foot.md): kAvatarPose and kAvatarAnim, NetId = owner << 24 | 1.
// Pure code (header only), unit-tested in v2/tests/test_avatar_wire.cpp.
#include "kinds.h"
#include "../engine/avatar.h"
#include "../net/codec.h"

namespace v2::avatarwire {

constexpr uint32_t kAvatarCounter = 1;   // every peer's avatar is its NetId counter 1
inline uint32_t AvatarId(uint8_t owner) { return ((uint32_t)owner << 24) | kAvatarCounter; }

// pose: worldId u64 | pos f32 x3 | quat f32 x4 | contextId i32 = 40 B
inline void EncodePose(const engine::avatar::Pose& p, net::Record& r) {
    net::Writer w(r.data, sizeof(r.data));
    w.U64(p.worldId);
    for (float f : p.pos) w.F32(f);
    for (float f : p.quat) w.F32(f);
    w.U32((uint32_t)p.contextId);
    r.kind = wire::kAvatarPose; r.mask = 0; r.len = (uint8_t)w.size();
}
inline bool DecodePose(const net::Record& r, engine::avatar::Pose& p) {
    if (r.kind != wire::kAvatarPose || r.len != 40) return false;
    net::Reader rd(r.data, r.len);
    p.worldId = rd.U64();
    for (float& f : p.pos) f = rd.F32();
    for (float& f : p.quat) f = rd.F32();
    p.contextId = (int32_t)rd.U32();
    return rd.ok();
}

// anim: alias u32 | channel u16 | layer i8 | isTransition u8 | ratio, timeScale, blendInLen, blendInStartFromEnd,
// blendInTargetStart f32 | blendInFlags u16 | blendCount u8 | blends f32 x blendCount | ovAlias u32 | ovChannel u16 | ovLayer i8
// = 38 + 4 n B (n <= 46: <= 222 B); 31 + 4 n (no overlay tail, older builds) still decodes with ovAlias 0
inline void EncodeAnim(const engine::avatar::Anim& a, net::Record& r) {
    net::Writer w(r.data, sizeof(r.data));
    w.U32(a.alias); w.U16(a.channel); w.U8((uint8_t)a.layer); w.U8(a.isTransition);
    w.F32(a.ratio); w.F32(a.timeScale); w.F32(a.blendInLen); w.F32(a.blendInStartFromEnd); w.F32(a.blendInTargetStart);
    w.U16(a.blendInFlags);
    const uint8_t n = a.blendCount > engine::avatar::kMaxBlends ? (uint8_t)engine::avatar::kMaxBlends : a.blendCount;
    w.U8(n);
    for (int i = 0; i < n; ++i) w.F32(a.blends[i]);
    w.U32(a.ovAlias); w.U16(a.ovChannel); w.U8((uint8_t)a.ovLayer);   // the layer-1 overlay tail (7 B)
    r.kind = wire::kAvatarAnim; r.mask = 0; r.len = (uint8_t)w.size();
}
inline bool DecodeAnim(const net::Record& r, engine::avatar::Anim& a) {
    if (r.kind != wire::kAvatarAnim || r.len < 31) return false;
    net::Reader rd(r.data, r.len);
    a.alias = rd.U32(); a.channel = rd.U16(); a.layer = (int8_t)rd.U8(); a.isTransition = rd.U8();
    a.ratio = rd.F32(); a.timeScale = rd.F32(); a.blendInLen = rd.F32(); a.blendInStartFromEnd = rd.F32();
    a.blendInTargetStart = rd.F32(); a.blendInFlags = rd.U16(); a.blendCount = rd.U8();
    if (a.blendCount > engine::avatar::kMaxBlends) return false;
    const bool tail = r.len == 38 + 4 * a.blendCount;   // a build without the overlay tail sends 31 + 4 n
    if (!tail && r.len != 31 + 4 * a.blendCount) return false;
    for (int i = 0; i < a.blendCount; ++i) a.blends[i] = rd.F32();
    a.ovAlias = 0; a.ovChannel = 0xFFFF; a.ovLayer = -1; a.ovPad = 0;
    if (tail) { a.ovAlias = rd.U32(); a.ovChannel = rd.U16(); a.ovLayer = (int8_t)rd.U8(); }
    return rd.ok();
}

}  // namespace v2::avatarwire

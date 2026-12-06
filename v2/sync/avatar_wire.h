#pragma once
// Wire form of the avatar records (docs/v2/design/phase2-foot.md): kAvatarPose and kAvatarAnim, NetId = owner << 24 | 1.
// Pure code (header only), unit-tested in v2/tests/test_avatar_wire.cpp.
#include "kinds.h"
#include "../engine/avatar.h"
#include "../engine/gear.h"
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
// | ovBlendN u8 | ovBlends f32 x m = 39 + 4 n + 4 m B (n <= 46, m <= 4: <= 239 B); 31 + 4 n and 38 + 4 n (older builds) still decode
inline void EncodeAnim(const engine::avatar::Anim& a, net::Record& r) {
    net::Writer w(r.data, sizeof(r.data));
    w.U32(a.alias); w.U16(a.channel); w.U8((uint8_t)a.layer); w.U8(a.isTransition);
    w.F32(a.ratio); w.F32(a.timeScale); w.F32(a.blendInLen); w.F32(a.blendInStartFromEnd); w.F32(a.blendInTargetStart);
    w.U16(a.blendInFlags);
    const uint8_t n = a.blendCount > engine::avatar::kMaxBlends ? (uint8_t)engine::avatar::kMaxBlends : a.blendCount;
    w.U8(n);
    for (int i = 0; i < n; ++i) w.F32(a.blends[i]);
    w.U32(a.ovAlias); w.U16(a.ovChannel); w.U8((uint8_t)a.ovLayer);   // the layer-1 overlay tail (8 + 4 m B)
    const uint8_t m = a.ovBlendN > engine::avatar::kOvBlends ? (uint8_t)engine::avatar::kOvBlends : a.ovBlendN;
    w.U8(m);
    for (int i = 0; i < m; ++i) w.F32(a.ovBlends[i]);
    r.kind = wire::kAvatarAnim; r.mask = 0; r.len = (uint8_t)w.size();
}
inline bool DecodeAnim(const net::Record& r, engine::avatar::Anim& a) {
    if (r.kind != wire::kAvatarAnim || r.len < 31) return false;
    net::Reader rd(r.data, r.len);
    a.alias = rd.U32(); a.channel = rd.U16(); a.layer = (int8_t)rd.U8(); a.isTransition = rd.U8();
    a.ratio = rd.F32(); a.timeScale = rd.F32(); a.blendInLen = rd.F32(); a.blendInStartFromEnd = rd.F32();
    a.blendInTargetStart = rd.F32(); a.blendInFlags = rd.U16(); a.blendCount = rd.U8();
    if (a.blendCount > engine::avatar::kMaxBlends) return false;
    // 31 + 4 n: no overlay tail (older builds); 38 + 4 n: the tail without blends (297a9f5); 39 + 4 n + 4 m: with m blends
    const int base = 31 + 4 * a.blendCount;
    const int extra = (int)r.len - base;
    const bool tail = extra >= 7;
    const bool tailBlends = extra >= 8;
    if (extra != 0 && extra != 7 && !(extra >= 8 && extra <= 8 + 4 * engine::avatar::kOvBlends && (extra - 8) % 4 == 0)) return false;
    for (int i = 0; i < a.blendCount; ++i) a.blends[i] = rd.F32();
    a.ovAlias = 0; a.ovChannel = 0xFFFF; a.ovLayer = -1; a.ovBlendN = 0; a.ovBlendTotal = 0;
    for (float& f : a.ovBlends) f = 0.0f;
    for (uint8_t& p : a.ovPad) p = 0;
    if (tail) { a.ovAlias = rd.U32(); a.ovChannel = rd.U16(); a.ovLayer = (int8_t)rd.U8(); }
    if (tailBlends) {
        a.ovBlendN = rd.U8();
        if (a.ovBlendN > engine::avatar::kOvBlends || extra != 8 + 4 * a.ovBlendN) return false;
        for (int i = 0; i < a.ovBlendN; ++i) a.ovBlends[i] = rd.F32();
    }
    return rd.ok();
}

// gear ([Coop] PuppetGear=2): fmt u8 (1) | n u8 | n x (type u8 | kind u8 | bone u8 | hidden u8 | quat f32x4 | pos f32x3)
// = 2 + 32 n B (n <= kMaxGear: <= 226 B). The local matrix goes as rotation (HookMath::FromMatrix) + translation row.
constexpr int kMaxGear = 7;
inline void EncodeGear(const engine::gear::Worn* g, int n, net::Record& r) {
    if (n > kMaxGear) n = kMaxGear;
    if (n < 0) n = 0;
    net::Writer w(r.data, sizeof(r.data));
    w.U8(1); w.U8((uint8_t)n);
    for (int i = 0; i < n; ++i) {
        w.U8(g[i].type); w.U8(g[i].kind); w.U8(g[i].bone); w.U8(g[i].hidden);
        HookMath::Transform m = g[i].local; HookMath::Quaternion q; HookMath::FromMatrix(&m, &q);
        w.F32(q.x); w.F32(q.y); w.F32(q.z); w.F32(q.w);
        w.F32(m.M41); w.F32(m.M42); w.F32(m.M43);
    }
    r.kind = wire::kAvatarGear; r.mask = 0; r.len = (uint8_t)w.size();
}
inline bool DecodeGear(const net::Record& r, engine::gear::Worn* g, int* n) {
    if (r.kind != wire::kAvatarGear || r.len < 2) return false;
    net::Reader rd(r.data, r.len);
    if (rd.U8() != 1) return false;
    const int k = rd.U8();
    if (k > kMaxGear || r.len != 2 + 32 * k) return false;
    for (int i = 0; i < k; ++i) {
        g[i].type = rd.U8(); g[i].kind = rd.U8(); g[i].bone = rd.U8(); g[i].hidden = rd.U8();
        HookMath::Quaternion q; q.x = rd.F32(); q.y = rd.F32(); q.z = rd.F32(); q.w = rd.F32();
        HookMath::Transform m; HookMath::ToMatrix(&q, &m);
        m.M41 = rd.F32(); m.M42 = rd.F32(); m.M43 = rd.F32(); m.M44 = 1.0f;
        g[i].local = m;
    }
    *n = k;
    return rd.ok();
}

}  // namespace v2::avatarwire

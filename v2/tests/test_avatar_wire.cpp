#include "test.h"
#include "../sync/avatar_wire.h"

#include <cstring>

using namespace v2;

TEST(avatar_wire_roundtrip) {
    engine::avatar::Pose p{};
    p.worldId = 0x0000000200A3FCE0ull; p.pos[0] = -4694.0f; p.pos[1] = 4056.9f; p.pos[2] = 5.9f;
    p.quat[2] = 0.38268343f; p.quat[3] = 0.9238795f; p.contextId = 4;
    net::Record r;
    avatarwire::EncodePose(p, r);
    CHECK(r.kind == wire::kAvatarPose && r.len == 40);
    engine::avatar::Pose q{};
    CHECK(avatarwire::DecodePose(r, q) && memcmp(&p, &q, sizeof(p)) == 0);

    engine::avatar::Anim a{};
    a.alias = 0xDEADBEEF; a.channel = 7; a.layer = 3; a.isTransition = 1; a.ratio = 0.25f; a.timeScale = 1.1f;
    a.blendInLen = 0.2f; a.blendInStartFromEnd = 0.0f; a.blendInTargetStart = 0.1f; a.blendInFlags = 0x0601;
    a.blendCount = engine::avatar::kMaxBlends; a.ovAlias = 0x8736485B; a.ovChannel = 1; a.ovLayer = 1;
    a.ovBlendN = 4; a.ovBlends[0] = 0.5f; a.ovBlends[1] = -0.25f; a.ovBlends[2] = 1.0f; a.ovBlends[3] = 0.0f;
    for (int i = 0; i < a.blendCount; ++i) a.blends[i] = i * 0.01f;
    avatarwire::EncodeAnim(a, r);
    CHECK(r.kind == wire::kAvatarAnim && r.len == 39 + 4 * 46 + 16 && r.len <= net::kMaxRecordPayload);
    engine::avatar::Anim b{};
    CHECK(avatarwire::DecodeAnim(r, b) && memcmp(&a, &b, sizeof(a)) == 0);
    // Two full records fit one datagram with the presence record: the per-tick STATE body.
    uint8_t buf[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(buf, sizeof(buf));
    const size_t off = net::BeginState(w, 1);
    net::Record pr; avatarwire::EncodePose(p, pr);
    CHECK(net::AddRecord(w, pr) && net::AddRecord(w, r));
    net::EndCount(w, off, 2);
    CHECK(w.size() == net::kStateHead + 2 * net::kRecordOverhead + 40 + 239);
}

TEST(avatar_wire_rejects) {
    net::Record r; engine::avatar::Anim a{}; engine::avatar::Pose p{};
    avatarwire::EncodeAnim(a, r);
    r.len -= 2;                                   // length disagrees with the blend count (-1 is the 7 B tail form)
    CHECK(!avatarwire::DecodeAnim(r, a));
    r.kind = wire::kAvatarPose;
    CHECK(!avatarwire::DecodePose(r, p));          // wrong length for a pose
    a.blendCount = 47;                             // clamped on encode
    avatarwire::EncodeAnim(a, r);
    CHECK(r.len == 39 + 4 * 46);
}

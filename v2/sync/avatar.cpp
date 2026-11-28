// sync/avatar (docs/v2/design/phase2-foot.md, order step 2): every tick, capture the local avatar (engine/avatar) and
// send it as two STATE records (kAvatarPose, kAvatarAnim) with NetId owner << 24 | 1; on receipt, keep the newest per
// peer and report it. No puppet yet: this step proves the capture and the stream (rates, alias changes, contexts).
#include "avatar.h"
#include "avatar_wire.h"
#include "kinds.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../net/net.h"

namespace v2::avatar {
namespace {

struct PeerView {
    bool                  have = false;
    engine::avatar::Pose  pose{};
    engine::avatar::Anim  anim{};
    uint64_t              stampUs = 0;
    uint32_t              poses = 0, anims = 0, aliasChanges = 0, lastAlias = 0;
};
PeerView g_peer[net::kMaxPeers];
uint32_t g_tx = 0, g_txFail = 0, g_noCapture = 0, g_decodeFail = 0;
uint64_t g_lastStatsUs = 0;

void OnPose(const net::InRecord& r) {
    if (r.peer >= net::kMaxPeers) return;
    engine::avatar::Pose p;
    if (!avatarwire::DecodePose(r.rec, p)) { ++g_decodeFail; return; }
    PeerView& v = g_peer[r.peer];
    if (!v.have)
        LOGI("[Avatar] first pose from peer %u: (%.1f, %.1f, %.1f) ctx %d world %016llX\n", r.peer, p.pos[0], p.pos[1],
             p.pos[2], p.contextId, (unsigned long long)p.worldId);
    v.have = true; v.pose = p; v.stampUs = r.stampUs; ++v.poses;
}

void OnAnim(const net::InRecord& r) {
    if (r.peer >= net::kMaxPeers) return;
    engine::avatar::Anim a;
    if (!avatarwire::DecodeAnim(r.rec, a)) { ++g_decodeFail; return; }
    PeerView& v = g_peer[r.peer];
    if (a.alias != v.lastAlias) ++v.aliasChanges;
    v.lastAlias = a.alias; v.anim = a; ++v.anims;
}

void Tick(void*, uint64_t nowUs) {
    if (net::LivePeers() > 0) {
        engine::avatar::Pose p; engine::avatar::Anim a;
        if (engine::avatar::CaptureLocal(p, a)) {
            uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
            net::Writer w(body, sizeof(body));
            const size_t off = net::BeginState(w, net::HostNowUs());
            net::Record pr, ar;
            pr.netId = ar.netId = avatarwire::AvatarId(net::SelfId());
            avatarwire::EncodePose(p, pr);
            avatarwire::EncodeAnim(a, ar);
            const bool ok = net::AddRecord(w, pr) && net::AddRecord(w, ar);
            net::EndCount(w, off, 2);
            if (ok && net::SendState(body, w.size())) ++g_tx; else ++g_txFail;
        } else {
            ++g_noCapture;
        }
    }
    if (nowUs - g_lastStatsUs < 5000000) return;
    g_lastStatsUs = nowUs;
    bool any = false;
    for (uint8_t id = 0; id < net::kMaxPeers; ++id) {
        PeerView& v = g_peer[id];
        if (!v.have) continue;
        any = true;
        LOGI("[Stats] avatar peer=%u poses=%u anims=%u aliasChanges=%u alias=%08X ctx=%d pos=(%.1f,%.1f,%.1f) blends=%u "
             "ts=%.2f ageUs=%lld tx=%u txFail=%u noCapture=%u decodeFail=%u\n", id, v.poses, v.anims, v.aliasChanges,
             v.lastAlias, v.pose.contextId, v.pose.pos[0], v.pose.pos[1], v.pose.pos[2], v.anim.blendCount,
             v.anim.timeScale, (long long)(net::HostNowUs() - v.stampUs), g_tx, g_txFail, g_noCapture, g_decodeFail);
        v.poses = v.anims = v.aliasChanges = 0;
    }
    if (!any) LOGI("[Stats] avatar peers=0 tx=%u txFail=%u noCapture=%u decodeFail=%u\n", g_tx, g_txFail, g_noCapture, g_decodeFail);
    g_tx = g_txFail = g_noCapture = 0;
}

}  // namespace

void Init() {
    if (!Cfg().avatar) { LOGI("[Avatar] off ([Coop] Avatar=0)\n"); return; }
    net::OnRecordKind(wire::kAvatarPose, &OnPose);
    net::OnRecordKind(wire::kAvatarAnim, &OnAnim);
    tick::Register("avatar", 300, &Tick);
}

}  // namespace v2::avatar

#include "avatar.h"
#include "HookMath.h"
#include "../core/mem.h"
#include "scimitar/World.h"
#include "scimitar/ManagedObject.h"
#include "scimitar/Entity.h"
#include "scimitar/WhiteRoomManager.h"
#include "scimitar/AI/AIEntityHelper.h"
#include "scimitar/AI/Human.h"
#include "scimitar/Components/ActionComponent.h"

#include <cstring>

namespace v2::engine::avatar {
namespace {
constexpr int kMainAiTrack = 1;      // v1 MAIN_AI_TRACK (phase1.cpp:66): locomotion / parkour contexts
constexpr int kLayerPrimary = 0;     // v1 ACTLAYER_PRIMARY (phase1.cpp:69)
}  // namespace

bool InWhiteRoom(void* world) {
    // v1 inWhiteRoom (phase1.cpp:403-409): the manager slot 0x02AC1E7C, its world handle at +24, handle idiom
    // obj = [0] & ([2] >> 31).
    uint32_t mgr = 0, hc = 0;
    if (!mem::Read(0x02AC1E7Cu, &mgr) || !mgr || !mem::Read(mgr + 24, &hc) || !hc) return false;
    const uint32_t wr = (uint32_t)(uintptr_t)mem::HandleObject((const void*)(uintptr_t)hc);
    return wr && wr == (uint32_t)(uintptr_t)world;
}

int Controllers(void* human, Ctl* out, int cap) {
    if (!human || !mem::Readable(human, 4)) return -1;
    ActionComponent* ac = ((Human*)human)->GetActionComponent();
    uint32_t arr = 0; uint16_t n = 0;
    if (!ac || !mem::Read((uintptr_t)ac + 100, &arr) || !mem::Read((uintptr_t)ac + 106, &n) || !arr || n > 32) return -1;
    int k = 0;
    for (int i = 0; i < n && k < cap; ++i) {
        uint32_t key = 0, ctrl = 0;
        if (!mem::Read(arr + 8 * i, &key) || !mem::Read(arr + 8 * i + 4, &ctrl)) break;
        const uint32_t ev = ctrl ? mem::ReadOr<uint32_t>(ctrl + 40, 0) : 0;
        const uint32_t act = ev ? mem::ReadOr<uint32_t>(ev + 680, 0) : 0;
        out[k].key = key; out[k].alias = act ? mem::ReadOr<uint32_t>(act + 8, 0) : 0;
        ++k;
    }
    return k;
}

bool PlayerMatrix(float m16[16]) {
    World* world = World::GetCurrentWorld();
    if (!world || InWhiteRoom(world)) return false;
    Entity* player = world->GetPlayer();
    return player && mem::Read(&player->m_GlobalMatrix, m16, 16 * sizeof(float));
}

bool CaptureLocal(Pose& pose, Anim& anim) {
    memset(&pose, 0, sizeof(pose));
    memset(&anim, 0, sizeof(anim));
    anim.channel = 0xFFFF; anim.timeScale = 1.0f; anim.blendInLen = -1.0f; anim.ovChannel = 0xFFFF;
    World* world = World::GetCurrentWorld();
    if (!world || InWhiteRoom(world)) return false;
    Entity* player = world->GetPlayer();
    if (!player) return false;
    Human* h = AIEntityHelper::GetHuman(player);
    if (!h) return false;
    pose.worldId = ((ManagedObject*)world)->GetObjectID();   // engine 009F0B50 (v1 1665)
    HookMath::Transform m;
    if (!mem::Read(&player->m_GlobalMatrix, &m, sizeof(m))) return false;
    pose.pos[0] = m.M41; pose.pos[1] = m.M42; pose.pos[2] = m.M43;
    HookMath::Quaternion q; HookMath::FromMatrix(&m, &q);
    pose.quat[0] = q.x; pose.quat[1] = q.y; pose.quat[2] = q.z; pose.quat[3] = q.w;
    pose.contextId = h->GetCurrentContextID(kMainAiTrack);

    ActionComponent* ac = h->GetActionComponent();
    if (!ac || !mem::Readable(ac, 0x40)) return true;   // pose only
    const float ts = ac->GetTimeScale(0, kLayerPrimary);
    anim.timeScale = ts > 0.0f ? ts : 1.0f;
    anim.ratio = ac->GetCurrentActionRatio(0, kLayerPrimary);
    const uint32_t ev = (uint32_t)(uintptr_t)ac->GetCurrentEvaluator(0, kLayerPrimary);
    uint8_t evType = 0;
    if (ev && mem::Readable((void*)(uintptr_t)ev, 0x2B0) && mem::Read(ev + 0xD4, &evType) && evType == 4) {
        mem::Read(ev + 0x1C8, &anim.blendInLen);
        mem::Read(ev + 0x1CC, &anim.blendInStartFromEnd);
        mem::Read(ev + 0x1D0, &anim.blendInTargetStart);
        mem::Read(ev + 0x1DC, &anim.blendInFlags);
        mem::Read(ev + 0x258, &anim.isTransition);
    }
    unsigned char mirrored = 0;
    const uint32_t act = (uint32_t)(uintptr_t)ac->GetCurrentAction(&mirrored, 0, kLayerPrimary);
    if (!act || !mem::Readable((void*)(uintptr_t)act, 0x14)) return true;
    mem::Read(act + 8, &anim.alias);
    uint32_t bpc = 0;
    if (mem::Read(act + 0x0C, &bpc) && bpc && mem::Readable((void*)(uintptr_t)bpc, 0x0A)) mem::Read(bpc + 8, &anim.channel);
    int32_t layer = 0;
    mem::Read(act + 0x10, &layer);
    anim.layer = (int8_t)(layer >= 0 && layer <= 15 ? layer : -1);
    // Blend factors on the controller channel 0 (v1 1762-1776: the whole 46-slot array; syncing 0..3 left the gait on walk).
    int n = ac->GetBlendFactorCount(0, kLayerPrimary);
    if (n < 0) n = 0;
    if (n > kMaxBlends) n = kMaxBlends;
    anim.blendCount = (uint8_t)n;
    for (int i = 0; i < n; ++i) anim.blends[i] = ac->GetBlendFactor((unsigned char)i, 0, kLayerPrimary);
    // The overlay on (channel 1, layer 1): GetCurrentAction 0x00666C80 returns null when the pair has no controller.
    unsigned char ovMir = 0;
    const uint32_t ov = (uint32_t)(uintptr_t)ac->GetCurrentAction(&ovMir, 1, 1);
    anim.ovChannel = 0xFFFF;
    if (ov && mem::Readable((void*)(uintptr_t)ov, 0x14)) {
        mem::Read(ov + 8, &anim.ovAlias);
        uint32_t obpc = 0;
        if (mem::Read(ov + 0x0C, &obpc) && obpc && mem::Readable((void*)(uintptr_t)obpc, 0x0A)) mem::Read(obpc + 8, &anim.ovChannel);
        int32_t ol = 0;
        mem::Read(ov + 0x10, &ol);
        anim.ovLayer = (int8_t)(ol >= 0 && ol <= 15 ? ol : -1);
        int on = ac->GetBlendFactorCount(1, 1);
        if (on < 0) on = 0;
        anim.ovBlendTotal = (uint8_t)(on > 255 ? 255 : on);
        if (on > kOvBlends) on = kOvBlends;
        anim.ovBlendN = (uint8_t)on;
        for (int i = 0; i < on; ++i) anim.ovBlends[i] = ac->GetBlendFactor((unsigned char)i, 1, 1);
    }
    return true;
}

}  // namespace v2::engine::avatar

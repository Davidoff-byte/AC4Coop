// engine/puppet: the drive (declared in puppet.h). v1 ApplyRemoteState at carry = 2 (phase1.cpp:3368-3607) and
// PuppetActionBlock (3035-3232), on the puppet's own Human update only.
#include "../core/finite.h"
#include "../core/log.h"
#include <cmath>
#include "puppet.h"
#include "movesdk.h"
#include "navrep_policy.h"
#include "../core/mem.h"
#include "scimitar/World.h"
#include "scimitar/Entity.h"
#include "scimitar/AI/AIEntityHelper.h"
#include "scimitar/AI/Human.h"
#include "scimitar/Components/ActionComponent.h"
#include "scimitar/Components/CharacterController.h"
#include "scimitar/Components/Component.h"

namespace v2::engine::puppet {
namespace {
constexpr int   kLayerPrimary = 0;            // v1 ACTLAYER_PRIMARY
constexpr int   kPersistAlways = 4;           // v1 ACTPERSIST_ALWAYS
constexpr int   kCollisionDisabled = 0x28;    // v1 kCollisionLayerDisabled (Layer::Disabled; PuppetCollisionLayer tpl 40)
constexpr float kMinBlendIn = 0.1f;           // v1 MinBlendInMs tpl 100
constexpr bool  kBlendTypeSafe = true;        // v1 BlendTypeSafe tpl 1 (crashctx 7792_1 at 0x006855D1)
bool KeyValid(int channel, int layer) { return layer >= 0 && layer <= 15 && channel >= 0 && channel <= 0xFFFF; }
uint32_t AliasOf(uint32_t act) { uint32_t a = 0; return act && mem::Read(act + 8, &a) ? a : 0; }

// [Coop] PuppetOverlay (bugs 2 and 7, 2026-12-05). play53 [Ctl]: the host played 6E447019 (action layer 1) on all its keys at
// t=133.6 s; the copy targeted it on the puppet's layer 1 (a.layer), every later primary was a layer-0 action, and the puppet
// kept 6E447019 on 10000001..1000000C for the rest of the run (host 55/89 pup lines, guest 19/76): the owner's stuck "aiming at
// the sky". The peer's own overlays (aim 8736485B.., sheathe/draw 8176F1BA/BB) were never sent.
//  - peer's layer 1 busy: target its overlay with the action's own channel / layer, once per change (SetTargetAction, as the
//    primary); skipped when it equals the primary alias (a whole-body action the primary copy already targeted, v1 PchanApply 1).
//  - peer's layer 1 idle and ours not: every layer-1 controller with an action gets sub_4C7700(ctrl, 0, 0) (thiscall, retn 8;
//    the engine's bulk stop sub_652080 -> sub_651FE0(i, 0, 0) -> 0x65205F; it blends out through an exit transition or falls
//    back to the sub_4ADD10 reset, ops/evidence/need-re-closure-presence-2026-11-27.md Q2; ctrl +0x28 null returns at
//    0x4C7712). Controllers from sub_666BB0 (key = channel | layer << 28). Retried every 15 frames while layer 1 still plays.
// UNVERIFIED live: that the stop leaves no frozen pose (Q2's open point) and that the overlays read right on the puppet.
uint64_t NowMs() { return (uint64_t)GetTickCount64(); }

void OvRelEnd(DriveState& st, int outcome, uint32_t cur) {
    DriveState::OvRel& r = st.ovRel;
    r.active = false; r.ready = true; r.outcome = outcome; r.cur = cur; r.ms = NowMs() - r.startMs;
}

void Overlay(ActionComponent* ac, const avatar::Anim& a, DriveState& st) {
    unsigned char mir = 0;
    const uint32_t cur = AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, 1, 1));
    const uint32_t prev = st.ovPrev;
    st.ovPrev = a.ovAlias;
    DriveState::OvRel& rel = st.ovRel;
    if (a.ovAlias && rel.active) OvRelEnd(st, 2, cur);
    if (!a.ovAlias && prev && !rel.ready) {   // a release: one record (an unread one is never overwritten)
        rel = {}; rel.active = true; rel.wasAlias = prev; rel.startMs = NowMs();
    }
    if (rel.active && !a.ovAlias) {
        ++rel.frames;
        if (!cur) OvRelEnd(st, 0, 0);
        else if (rel.frames >= 180) OvRelEnd(st, 1, cur);
        else if (a.alias && a.layer >= 1) { ++rel.blocked; rel.blockAlias = a.alias; rel.blockLayer = (uint32_t)a.layer; }
    }
    if (a.ovAlias) {
        st.ovStopCd = 0;
        if (a.ovAlias != st.ovLast) {
            st.ovLast = a.ovAlias;
            if (a.ovAlias == a.alias) ++st.ovWhole;
            else if (!KeyValid((int)a.ovChannel, (int)a.ovLayer) || a.ovLayer < 1) ++st.ovKeyRejects;
            else if (cur != a.ovAlias) {   // re-forcing a current action crashes (v1 3055)
                ac->SetTargetAction((int)a.ovAlias, 0, 0, (int)a.ovChannel, (int)a.ovLayer);
                ++st.ovSets;
            }
            return;
        }
        // The peer's overlay blend factors (play54: the aim pose points at the sky), on every layer-1 controller playing it,
        // persistence ALWAYS as the primary's (v1 3180-3202). UNVERIFIED that these carry the aim direction.
        if (!a.ovBlendN || cur != a.ovAlias) return;
        uint32_t arr = 0; uint16_t n = 0;
        if (!mem::Read((uintptr_t)ac + 100, &arr) || !mem::Read((uintptr_t)ac + 106, &n) || !arr || n > 32) return;
        for (int k = 0; k < n; ++k) {
            uint32_t key = 0;
            if (!mem::Read(arr + 8 * k, &key)) break;
            if ((key >> 28) != 1) continue;
            const int ch = (int)(key & 0x0FFFFFFFu);
            if (AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, ch, 1)) != a.ovAlias) continue;
            int bn = ac->GetBlendFactorCount(ch, 1);
            if (bn > a.ovBlendN) bn = a.ovBlendN;
            for (int i = 0; i < bn; ++i) {
                ac->SetBlendFactorPersistence((unsigned char)i, kPersistAlways, ch, 1);
                ac->SetBlendFactor((unsigned char)i, a.ovBlends[i], ch, 1);
            }
            if (bn > 0) ++st.ovBlendWrites;
        }
        return;
    }
    st.ovLast = 0;
    if (!cur || (a.alias && a.layer >= 1)) return;   // a primary on layer 1 (6E447019's kind) is the copy's own target
    if (st.ovStopCd > 0) { --st.ovStopCd; return; }
    st.ovStopCd = 15;
    uint32_t arr = 0; uint16_t n = 0;
    if (!mem::Read((uintptr_t)ac + 100, &arr) || !mem::Read((uintptr_t)ac + 106, &n) || !arr || n > 32) return;
    uint32_t keys[32]; int nk = 0;
    for (int i = 0; i < n; ++i) {
        uint32_t key = 0;
        if (!mem::Read(arr + 8 * i, &key)) break;
        if ((key >> 28) == 1) keys[nk++] = key;
    }
    ++st.ovStops;
    if (rel.active) ++rel.stops;
    for (int i = 0; i < nk; ++i) {
        const int ch = (int)(keys[i] & 0x0FFFFFFFu);
        void* ctrl = ((void*(__thiscall*)(void*, int, int))0x00666BB0)(ac, ch, 1);
        if (!ctrl || !mem::Readable(ctrl, 0x80) || !mem::ReadOr<uint32_t>((uintptr_t)ctrl + 0x28, 0)) continue;
        ((void(__thiscall*)(void*, char, int))0x004C7700)(ctrl, 0, 0);
        ++st.ovStopCtrls;
        if (rel.active) ++rel.ctrls;
    }
}
}  // namespace

void* HumanOf(void* ent) { return ent ? (void*)AIEntityHelper::GetHuman((Entity*)ent) : nullptr; }

// ---- [Coop] NavReplica: the movement SDK's phase 4 proof of concept (docs/v2/design/nav-replica.md) -------------------
// The body moves itself the way the engine moves NPCs: behaviour on, the character controller drives the entity, and the
// nav service is given NavigateTo toward the peer (engine/movesdk). Port of v1 NativeReplica v7 (phase1.cpp:2130-2400,
// solo-tested oracle 4/4 at v9), with one deviation: v1 took the speed class from the peer's packet intention (destSpeed,
// sprint); here it comes from the peer's measured planar speed. UNVERIFIED in v2: everything below; thresholds are v1's.
namespace {
constexpr float kSnapM = 3.0f, kSnapDzM = 2.0f;      // v1 NativeReplicaSnapCm 300, |dz| > 2 m
constexpr float kBlendDeadM = 0.5f;                  // v1: blended correction between 0.5 m and the snap limit
constexpr float kBlendMps = 1.5f, kBoostMps = 4.0f;  // v1 NativeReplicaBlendCmS 150, NativeReplicaStartBoostCmS 400
constexpr float kLeadS = 0.45f;                      // v1 v4: velocity lead 0.45 s
constexpr float kReissueM = 0.5f;                    // v1: re-issue when the goal moved > 0.5 m
constexpr uint64_t kKeepaliveMs = 2000;              // v1 v5: 2 s keepalive

using navrep::SpeedClass;   // engine/navrep_policy.h (unit-tested)

void WritePos(Entity* ent, const float p[3]) {   // own rotation kept, translation moved (v1 blended correction)
    HookMath::Transform cur;
    if (!mem::Read(&ent->m_GlobalMatrix, &cur, sizeof(cur))) return;
    cur.M41 = p[0]; cur.M42 = p[1]; cur.M43 = p[2];
    if (finite::WriteOk("puppet::DriveNav", ent, cur)) ent->SetGlobalMatrixInternal(&cur, true);
}
}  // namespace

void DriveNav(Entity* ent, Human* h, HookMath::Transform& m, DriveState& st) {
    DriveState::NavRep& n = st.nav;
    ++n.frames; ++st.applies;
    if (n.frames % 120 == 1)   // ~2 s at 60 fps: the PoC's counters (docs/v2/design/nav-replica.md oracle inputs)
        LOGI("[NavRep] frames %u calls %u snaps %u blends %u skips %u notReady %u entries %u err %.2f m speed %d own %.2f m/s blendM %.1f\n",
             n.frames, n.calls, n.snaps, n.blends, n.skips, n.notReady, n.entries, n.err, n.speed, n.ownSpd, n.blendM);
    if (!movesdk::Ready()) { ++n.notReady; return; }
    if (st.bhvState != 1) {   // behaviour on: the body's own statechart and nav service run (v1 design step 1)
        void* bhv = ent->GetBehaviorComponent();
        st.bhv = bhv;
        if (bhv && mem::Readable(bhv, 8)) { ((Component*)bhv)->SetEnabled(true); st.bhvState = 1; ++st.bhvToggles; }
        n.on = false;
        return;
    }
    CharacterController* cc = (CharacterController*)h->GetCharacterComponent();
    if (cc && mem::Readable(cc, 0x600)) cc->m_DriveEntity = true;
    const uint64_t now = NowMs();
    const float t[3] = { m.M41, m.M42, m.M43 };
    float a[3] = {};
    { HookMath::Transform cur; if (mem::Read(&ent->m_GlobalMatrix, &cur, sizeof(cur))) { a[0] = cur.M41; a[1] = cur.M42; a[2] = cur.M43; } }
    if (!n.on) {   // first frame (or back from another context): snap once, then walk
        ent->SetGlobalMatrixInternal(&m, true);
        ++n.snaps; ++n.entries; n.on = true; n.lastMs = now; n.sentMs = 0; n.vel[0] = n.vel[1] = 0; n.ownSpd = 0;
        for (int i = 0; i < 3; ++i) { n.lastT[i] = t[i]; n.lastA[i] = t[i]; st.actual[i] = t[i]; }
        return;
    }
    const float dt = (float)(now - n.lastMs) / 1000.0f;
    if (dt > 0.001f && dt < 0.5f) {
        const float vx = (t[0] - n.lastT[0]) / dt, vy = (t[1] - n.lastT[1]) / dt;
        n.vel[0] = 0.7f * n.vel[0] + 0.3f * vx; n.vel[1] = 0.7f * n.vel[1] + 0.3f * vy;
        const float ox = (a[0] - n.lastA[0]) / dt, oy = (a[1] - n.lastA[1]) / dt;
        n.ownSpd = 0.7f * n.ownSpd + 0.3f * sqrtf(ox * ox + oy * oy);
    }
    for (int i = 0; i < 3; ++i) { n.lastT[i] = t[i]; n.lastA[i] = a[i]; }
    n.lastMs = now;
    const float ex = t[0] - a[0], ey = t[1] - a[1], dz = t[2] - a[2];
    n.err = sqrtf(ex * ex + ey * ey);
    const float peerSpd = sqrtf(n.vel[0] * n.vel[0] + n.vel[1] * n.vel[1]);
    if (n.err > kSnapM || fabsf(dz) > kSnapDzM) {
        ent->SetGlobalMatrixInternal(&m, true);
        ++n.snaps;
        for (int i = 0; i < 3; ++i) { a[i] = t[i]; n.lastA[i] = t[i]; }
    } else if (n.err > kBlendDeadM && dt > 0.0f && dt < 0.5f) {
        const bool start = n.ownSpd + 1.0f < peerSpd && peerSpd > 1.0f;   // v1 start boost: > 1 m/s slower, moving peer
        float step = (start ? kBoostMps : kBlendMps) * dt;
        if (step > n.err - kBlendDeadM) step = n.err - kBlendDeadM;
        a[0] += ex / n.err * step; a[1] += ey / n.err * step;
        n.blendM += step;
        WritePos(ent, a);
        ++n.blends;
    }
    for (int i = 0; i < 3; ++i) st.actual[i] = a[i];
    void* svc = movesdk::NavService(ent);
    if (!svc) { ++n.skips; return; }
    movesdk::NavStart(svc);
    if (movesdk::NavLocate(svc) != movesdk::kDone) { ++n.skips; return; }
    const float along = peerSpd > 0.3f ? (ex * n.vel[0] + ey * n.vel[1]) / peerSpd : 0.0f;
    const int cls = SpeedClass(peerSpd, along, n.ownSpd, n.err);
    float lead = kLeadS;
    if (peerSpd > 0.3f && n.ownSpd < 1.0f && peerSpd * lead < 2.0f) lead = 2.0f / peerSpd;   // v1 v5: >= 2 m ahead at starts
    float goal[3] = { t[0] + n.vel[0] * lead, t[1] + n.vel[1] * lead, t[2] };
    if (cls == (int)movesdk::Speed::Stop) { goal[0] = a[0]; goal[1] = a[1]; goal[2] = a[2]; }
    const float gx = goal[0] - n.sent[0], gy = goal[1] - n.sent[1];
    if (n.sentMs && cls == n.sentSpeed && gx * gx + gy * gy < kReissueM * kReissueM && now - n.sentMs < kKeepaliveMs) return;
    movesdk::Vec4 pos = { goal[0], goal[1], goal[2], 1.0f };
    movesdk::Vec4 dir = { 0, 1, 0, 0 };   // UNVERIFIED what the facing argument does in motion (v1 open item)
    if (peerSpd > 0.3f) { dir.x = n.vel[0] / peerSpd; dir.y = n.vel[1] / peerSpd; }
    if (movesdk::NavigateTo(svc, pos, (movesdk::Speed)cls, dir) != movesdk::kDone) { ++n.skips; return; }
    ++n.calls; n.speed = cls; n.sentSpeed = cls; n.sentMs = now;
    for (int i = 0; i < 3; ++i) n.sent[i] = goal[i];
}

void Drive(void* entv, void* humanv, HookMath::Transform& m, const avatar::Anim& a, int ctx, DriveState& st) {
    Entity* ent = (Entity*)entv;
    Human* h = (Human*)humanv;
    if (!ent || !h) return;
    if (!mem::ReadOr<uint32_t>((uintptr_t)ent + 0x60, 0)) { ++st.noComponents; return; }   // see DriveState::noComponents
    if (!finite::WriteOk("puppet::Drive", ent, m)) return;
    if (st.navReplica && ctx == 4 && !st.fight) { DriveNav(ent, h, m, st); return; }   // [Coop] NavReplica
    if (st.nav.on) { st.nav.on = false; st.lastAlias = 0; st.casDone = false; }    // leaving: the copy path re-takes the body
    ++st.applies;
    ent->SetGlobalMatrixInternal(&m, true);
    { HookMath::Transform now; if (mem::Read(&ent->m_GlobalMatrix, &now, sizeof(now))) { st.actual[0] = now.M41; st.actual[1] = now.M42; st.actual[2] = now.M43; } }
    // We own the position: the character controller must not drive the entity (v1 3583-3607, every apply), and the
    // capsule leaves collision once (layer Disabled; with updatePhysics on the boots stay on the ground, brain-s0:872).
    CharacterController* cc = (CharacterController*)h->GetCharacterComponent();
    if (cc && mem::Readable(cc, 0x600)) {
        cc->m_DriveEntity = false;
        if (!st.collisionDone) {
            ((char(__thiscall*)(void*, int))0x00636480)((void*)&cc->m_FilterInfo, kCollisionDisabled);
            st.collisionDone = true;
        }
    }
    // Behaviour off (carry = 2: we animate) or, in fight mode, on; each toggle is followed by 4 frames with no action
    // writes (v1 3466-3490).
    // Fight mode with the behaviour on (v1's passing setup: its ground puppet fought with the behaviour enabled). The
    // stall once blamed on the toggle (runs 3/4/6) follows the host's own fight by ~30 s instead (runs 2/3/4/6/7, and none
    // in run 8 without a host fight). S-combat run 8, behaviour off: the puppet fought natively 40 s, 0 FDEs on it.
    constexpr bool kFightBehaviourOn = true;
    const int wantBhv = (st.fight && kFightBehaviourOn) ? 1 : 0;
    if (st.bhvState != wantBhv) {
        void* bhv = ent->GetBehaviorComponent();
        st.bhv = bhv;
        if (bhv && mem::Readable(bhv, 8)) {
            ((Component*)bhv)->SetEnabled(wantBhv != 0);
            st.bhvState = wantBhv; st.switchCd = 4; st.casDone = false; st.lastAlias = 0; ++st.bhvToggles;
        }
        return;
    }
    if (st.fight != st.lastFight) {   // entering / leaving fight mode: 4 quiet frames, then the FSM or the copy owns actions
        st.lastFight = st.fight; st.switchCd = 4; st.lastAlias = 0; ++st.fightToggles;
        if (!st.fight) st.casDone = false;
        return;
    }
    if (st.switchCd > 0) { --st.switchCd; return; }
    if (st.fight) { ++st.fightFrames; return; }   // the puppet's own fight state machine animates it
    ActionComponent* ac = h->GetActionComponent();
    if (!ac || !mem::Readable(ac, 0x40)) return;
    // The local player's CharacterActionSet, once (v1 3042-3053): the puppet's actions resolve to Edward's clips.
    if (!st.casDone) {
        World* w = World::GetCurrentWorld();
        Entity* lp = w ? w->GetPlayer() : nullptr;
        Human* lph = lp ? AIEntityHelper::GetHuman(lp) : nullptr;
        ActionComponent* lac = lph ? lph->GetActionComponent() : nullptr;
        if (lac && mem::Readable(lac, 0x40)) { ac->ActivateCharacterActionSet((char*)lac + 0x18); st.casDone = true; }
    }
    { unsigned char m0 = 0; st.curAlias = AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&m0, 0, kLayerPrimary));
      st.curRatio = ac->GetCurrentActionRatio(0, kLayerPrimary); }
    DriveState::Match& mb = st.match[ctx >= 0 && ctx < 32 ? ctx : 31];
    if (st.lastAlias && !st.stale) {   // did the engine keep last frame's target until now?
        unsigned char mir0 = 0;
        ++mb.keptScored;
        if (AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir0, 0, kLayerPrimary)) == st.lastAlias) ++mb.kept;
    }
    // The peer's action, only when it changed and the puppet is not already playing it (re-forcing a current action
    // crashes, v1 3055-3059).
    if (a.alias && a.alias != st.lastAlias) {
        if (!KeyValid((int)a.channel, (int)a.layer)) {
            ++st.keyRejects;
        } else {
            unsigned char mir = 0;
            const uint32_t cur = AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, 0, a.layer));
            if (cur != a.alias) {
                ac->SetTargetAction((int)a.alias, 0, 0, (int)a.channel, (int)a.layer);
                ++st.aliasSet;
                if (a.ratio > 0.0f && a.ratio < 1.0f) ac->SetCurrentActionRatio(a.ratio, 0, false, false, kLayerPrimary);
                if (a.blendInLen >= 0.0f) { st.fix = a; st.blendFixWait = 10; }
            }
        }
        st.lastAlias = a.alias;
        st.retargetCd = st.retargetFrames;
    } else if (st.retargetFrames > 0 && a.alias && a.alias == st.lastAlias && KeyValid((int)a.channel, (int)a.layer)) {
        // Same peer action, but the engine did not take our target: try again (never while it already plays it, the
        // re-force crash rule above).
        unsigned char mir = 0;
        const uint32_t cur = AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, 0, a.layer));
        if (cur == a.alias) {
            if (st.retargetCd < st.retargetFrames) ++st.retargetTook;   // took after at least one retry window
            st.retargetCd = st.retargetFrames;
        } else if (--st.retargetCd <= 0) {
            ac->SetTargetAction((int)a.alias, 0, 0, (int)a.channel, (int)a.layer);
            ++st.retargets; ++st.aliasSet;
            st.retargetCd = st.retargetFrames;
        }
    }
    // Blend-in fix (v1 3107-3178): once the current evaluator plays the targeted action, give it the peer's descriptor.
    if (st.blendFixWait > 0) {
        const uint32_t ev = (uint32_t)(uintptr_t)ac->GetCurrentEvaluator(0, kLayerPrimary);
        uint8_t evType = 0, trans = 1; uint32_t evAct = 0;
        const bool ok = ev && mem::Readable((void*)(uintptr_t)ev, 0x2C0) && mem::Read(ev + 0xD4, &evType) && evType == 4 &&
                        mem::Read(ev + 0x2A8, &evAct) && AliasOf(evAct) == st.fix.alias && mem::Read(ev + 0x258, &trans) &&
                        trans == 0;
        if (ok) {
            float t = 0; uint16_t wasFl = 0;
            mem::Read(ev + 0xE0, &t); mem::Read(ev + 0x1DC, &wasFl);
            uint16_t fl = st.fix.blendInFlags; float len = st.fix.blendInLen;
            if ((fl & 7) == 6) fl = (uint16_t)((fl & ~7) | 1);     // AROLLBROLL_WITHRATIO needs ratio keys we do not copy
            bool write = true;
            if ((fl & 7) == 0) { if ((wasFl & 7) != 0) write = false; else { fl = (uint16_t)((fl & ~7) | 1); len = kMinBlendIn; } }
            if (write && t < len) {
                const uint32_t evNow = (uint32_t)(uintptr_t)ac->GetCurrentEvaluator(0, kLayerPrimary);
                if (evNow != ev || !mem::Readable((void*)(uintptr_t)ev, 0x2C0) || mem::ReadOr<uint8_t>(ev + 0x258, 1) != 0) {
                    write = false;
                } else if (kBlendTypeSafe && mem::ReadOr<uint32_t>(ev + 0x1E4, 1) == 0) {
                    const unsigned ty = fl & 7;
                    if (ty == 2 || ty == 4) fl = (uint16_t)((fl & ~7) | (ty - 1));
                    else if (ty == 5) write = false;
                }
                if (write) {
                    *(float*)(uintptr_t)(ev + 0x1C8) = len;
                    *(float*)(uintptr_t)(ev + 0x1CC) = st.fix.blendInStartFromEnd;
                    *(float*)(uintptr_t)(ev + 0x1D0) = st.fix.blendInTargetStart;
                    *(uint16_t*)(uintptr_t)(ev + 0x1DC) = fl;
                    *(float*)(uintptr_t)(ev + 0xE4) = len;
                    ++st.blendFixes;
                }
            }
            st.blendFixWait = 0;
        } else {
            --st.blendFixWait;
        }
    }
    // Blend factors (persist ALWAYS, else the action update resets them: v1 3180-3202) and time scale (3203-3210).
    if (a.alias) {
        int n = a.blendCount;
        const int pn = ac->GetBlendFactorCount(0, kLayerPrimary);
        if (pn < n) n = pn;
        for (int i = 0; i < n; ++i) {
            ac->SetBlendFactorPersistence((unsigned char)i, kPersistAlways, 0, kLayerPrimary);
            ac->SetBlendFactor((unsigned char)i, a.blends[i], 0, kLayerPrimary);
        }
        if (a.timeScale > 0.01f) {
            ac->SetTimeScalePersistence(kPersistAlways, 0, kLayerPrimary);
            ac->SetTimeScale(a.timeScale, 0, kLayerPrimary, false);
        }
        // [Coop] PuppetOverlay, play55: a whole-body action plays on every controller (pistol aim 1E8A301F: keys 0..C and
        // 10000001..C), each with its own blend factors; the aim angle is one of them ([Aim] self: (1,1) index 3 0.36 -> 0.48
        // while aiming). Only (0,0) got the copy, so the arms kept the defaults: aimed at the sky. Same values on every other
        // controller playing the primary alias. UNVERIFIED that the owner's channels share (0,0)'s values.
        if (st.overlay && n > 0) {
            uint32_t arr = 0; uint16_t cn = 0;
            if (mem::Read((uintptr_t)ac + 100, &arr) && mem::Read((uintptr_t)ac + 106, &cn) && arr && cn <= 32) {
                const bool fresh = st.allBlendAlias != a.alias;
                st.allBlendAlias = a.alias;
                for (int k = 0; k < cn; ++k) {
                    uint32_t key = 0;
                    if (!mem::Read(arr + 8 * k, &key)) break;
                    if (key == 0) continue;   // (0, 0): done above
                    const int ch = (int)(key & 0x0FFFFFFFu), ly = (int)(key >> 28);
                    if (!KeyValid(ch, ly)) continue;
                    unsigned char m2 = 0;
                    if (AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&m2, ch, ly)) != a.alias) continue;
                    int bn = ac->GetBlendFactorCount(ch, ly);
                    if (bn > n) bn = n;
                    for (int i = 0; i < bn; ++i) {
                        if (fresh) ac->SetBlendFactorPersistence((unsigned char)i, kPersistAlways, ch, ly);
                        ac->SetBlendFactor((unsigned char)i, a.blends[i], ch, ly);
                    }
                    if (bn > 0) ++st.allBlendWrites;
                }
            }
        }
    }
    if (st.overlay) Overlay(ac, a, st);
    // Alias match, after our writes (v1 ActMatchNote: layer 0 only, the puppet's current action vs the given alias).
    if (st.stale) return;   // no pose from the peer for >= 400 ms: nothing current to match against
    ++mb.frames;
    if (!a.alias) ++mb.rxZero;
    else {
        if (a.alias == 0xFFFFFFFFu) ++mb.rxNone;
        unsigned char mir = 0;
        if (AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, 0, kLayerPrimary)) == a.alias) ++mb.match;
    }
}

void BlendsOf(void* humanv, int channel, int layer, float out[4], uint32_t* alias) {
    for (int i = 0; i < 4; ++i) out[i] = 0.0f;
    *alias = 0;
    Human* h = (Human*)humanv;
    ActionComponent* ac = h ? h->GetActionComponent() : nullptr;
    if (!ac || !mem::Readable(ac, 0x40)) return;
    unsigned char mir = 0;
    *alias = AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, channel, layer));
    if (!*alias) return;
    int n = ac->GetBlendFactorCount(channel, layer);
    for (int i = 0; i < 4 && i < n; ++i) out[i] = ac->GetBlendFactor((unsigned char)i, channel, layer);
}

int NavTick(void* ent, DriveState& st) {
    // Addresses, guards and the start rule live in engine/movesdk (R7); behaviour unchanged from the inline version.
    void* svc = movesdk::NavService(ent);
    if (!svc || !movesdk::Ready()) return -1;
    if (st.navSvc != svc) {
        st.navSvc = svc;
        if (movesdk::NavStart(svc) == movesdk::kDone) ++st.navStarts;
    }
    if (movesdk::NavLocate(svc) != movesdk::kDone) { ++st.navSkips; return 0; }
    ++st.navTicks;
    return 1;
}

}  // namespace v2::engine::puppet

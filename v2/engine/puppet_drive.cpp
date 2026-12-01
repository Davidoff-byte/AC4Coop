// engine/puppet: the drive (declared in puppet.h). v1 ApplyRemoteState at carry = 2 (phase1.cpp:3368-3607) and
// PuppetActionBlock (3035-3232), on the puppet's own Human update only.
#include "puppet.h"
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
}  // namespace

void* HumanOf(void* ent) { return ent ? (void*)AIEntityHelper::GetHuman((Entity*)ent) : nullptr; }

void Drive(void* entv, void* humanv, HookMath::Transform& m, const avatar::Anim& a, int ctx, DriveState& st) {
    Entity* ent = (Entity*)entv;
    Human* h = (Human*)humanv;
    if (!ent || !h) return;
    if (!mem::ReadOr<uint32_t>((uintptr_t)ent + 0x60, 0)) { ++st.noComponents; return; }   // see DriveState::noComponents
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
    DriveState::Match& mb = st.match[ctx >= 0 && ctx < 32 ? ctx : 31];
    if (st.lastAlias) {   // did the engine keep last frame's target until now?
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
    }
    // Alias match, after our writes (v1 ActMatchNote: layer 0 only, the puppet's current action vs the given alias).
    ++mb.frames;
    if (!a.alias) ++mb.rxZero;
    else {
        unsigned char mir = 0;
        if (AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, 0, kLayerPrimary)) == a.alias) ++mb.match;
    }
}

int NavTick(void* ent, DriveState& st) {
    uint32_t aic = 0, svc = 0, vt = 0;
    if (!ent || !mem::Read((uintptr_t)ent + 0xE8, &aic) || !aic || !mem::Read(aic + 0x94, &svc) || !svc ||
        !mem::Read(svc, &vt) || vt != 0x026F4B70u) return -1;                       // CSrvNavigation
    if (mem::ReadOr<uint32_t>(0x026F4B70u + 45u * 4u, 0) != 0x0179CDF0u) return -1;   // slot 45 as read in IDA
    if (st.navSvc != (void*)(uintptr_t)svc) {
        st.navSvc = (void*)(uintptr_t)svc;
        uint16_t started = 0xFFFF; uint32_t owner = 1;
        mem::Read(svc + 0xA, &started); mem::Read(svc + 0x88, &owner);
        if (started == 0 && owner == 0) { ((int(__thiscall*)(void*))0x00A011D0u)((void*)(uintptr_t)svc); ++st.navStarts; }
    }
    uint32_t nctx = 0, n4 = 0, h40 = 0;
    if (!mem::Read(svc + 0x84, &nctx) || !nctx || !mem::Read(nctx + 4, &n4) || !n4 || !mem::Read(n4 + 0x40, &h40) || !h40) {
        ++st.navSkips;
        return 0;
    }
    ((void(__thiscall*)(void*))0x0179CDF0u)((void*)(uintptr_t)svc);
    ++st.navTicks;
    return 1;
}

}  // namespace v2::engine::puppet

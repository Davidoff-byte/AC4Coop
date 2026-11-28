#include "npc.h"
#include "../core/mem.h"
#include "scimitar/World.h"
#include "scimitar/Entity.h"
#include "scimitar/AI/AIEntityHelper.h"
#include "scimitar/AI/Human.h"
#include "scimitar/Components/ActionComponent.h"
#include "scimitar/Components/CharacterController.h"
#include "scimitar/Components/Component.h"

#include <cstring>

namespace v2::engine::npc {
namespace {

constexpr uint32_t kVtSkeleton = 0x01E41E58;     // v1 7957
constexpr uint32_t kVtBhvGenericNpc = 0x026E34D8;  // v1 7958: excludes BhvAssassin (player, puppet)
constexpr uint32_t kVtNpcHealth = 0x02712F60;    // CSrvNPCHealth, v1 15202
constexpr int      kLayerPrimary = 0;

// The entity's component array (e+0x60, u16 count at e+0x66, v1 "authoritative count, never +0x64"): skeleton and the
// BhvGenericNPC component.
bool Components(uint32_t e, bool& skel, uint32_t& bhv) {
    skel = false; bhv = 0;
    uint16_t n = 0; uint32_t data = 0;
    if (!mem::Read(e + 0x66, &n) || n < 1 || n > 96 || !mem::Read(e + 0x60, &data) || !data) return false;
    uint32_t comps[96];
    if (!mem::Read((const void*)(uintptr_t)data, comps, n * 4u)) return false;
    for (int k = 0; k < n; ++k) {
        const uint32_t vt = comps[k] ? mem::ReadOr<uint32_t>(comps[k], 0) : 0;
        if (vt == kVtSkeleton) skel = true;
        if (vt == kVtBhvGenericNpc) bhv = comps[k];
    }
    return true;
}

uint32_t HealthOf(uint32_t ai) {   // v1 FindHealthInAI
    uint32_t arr = 0; uint16_t n = 0;
    if (!ai || !mem::Read(ai + 0x70, &arr) || !mem::Read(ai + 0x76, &n) || !arr || !n || n > 64) return 0;
    uint32_t svcs[64];
    if (!mem::Read((const void*)(uintptr_t)arr, svcs, n * 4u)) return 0;
    for (int k = 0; k < n; ++k) if (svcs[k] && mem::ReadOr<uint32_t>(svcs[k], 0) == kVtNpcHealth && mem::Readable((void*)(uintptr_t)svcs[k], 0x70)) return svcs[k];
    return 0;
}

uint32_t AliasOf(uint32_t act) { return act ? mem::ReadOr<uint32_t>(act + 8, 0) : 0; }

}  // namespace

bool IsFighterRole(int role) {
    switch (role) { case 1: case 3: case 5: case 6: case 15: case 16: case 17: case 23: case 25: case 28: return true; default: return false; }
}

void* HumanOf(void* ent) { return ent ? (void*)AIEntityHelper::GetHuman((Entity*)ent) : nullptr; }

int Scan(const float (*centers)[3], int nCenters, float radius, bool fightersOnly, Guard* out, int cap) {
    World* world = World::GetCurrentWorld();
    if (!world || cap <= 0) return 0;
    Entity* player = world->GetPlayer();
    BigArrayData list;
    if (!mem::Read(&world->m_EntityManager.m_Entities, &list, sizeof(list)) || !list.m_ArrayData || list.m_Size <= 0) return 0;
    const int nobj = list.m_Size > 20000 ? 20000 : list.m_Size;
    const float r2 = radius * radius;
    int n = 0;
    for (int i = 0; i < nobj && n < cap; ++i) {
        uint32_t hc = 0, e = 0;
        if (!mem::Read((uintptr_t)list.m_ArrayData + 4u * i, &hc) || !hc || !mem::Read(hc, &e) || !e || e == (uint32_t)(uintptr_t)player) continue;
        HookMath::Transform m;
        if (!mem::Read(&((Entity*)(uintptr_t)e)->m_GlobalMatrix, &m, sizeof(m))) continue;
        bool inRange = false;
        for (int c = 0; c < nCenters && !inRange; ++c) {
            const float dx = m.M41 - centers[c][0], dy = m.M42 - centers[c][1], dz = m.M43 - centers[c][2];
            inRange = dx * dx + dy * dy + dz * dz <= r2;
        }
        if (!inRange) continue;
        bool skel; uint32_t bhv;
        if (!Components(e, skel, bhv) || !skel || !bhv) continue;
        uint32_t kr = 0;
        if (!mem::Read(e + 0x9C, &kr)) continue;
        const int kind = (int)(kr & 7u), role = (int)((kr >> 3) & 0x3Fu);
        if (fightersOnly && !((kind == 2 || kind == 3) && IsFighterRole(role))) continue;
        const uint32_t ai = (uint32_t)(uintptr_t)AIEntityHelper::GetEntityAI((Entity*)(uintptr_t)e);
        if (!ai || !mem::Readable((void*)(uintptr_t)ai, 0xC0)) continue;
        const uint32_t hp = HealthOf(ai);
        if (!hp) continue;
        Guard& g = out[n];
        memset(&g, 0, sizeof(g));
        g.ent = (void*)(uintptr_t)e;
        mem::Read(hc + 0x0C, &g.objId);
        g.arch = (uint16_t)(mem::ReadOr<uint32_t>(bhv + 0x14, 0) & 0xFFFF);
        g.kind = (uint8_t)kind; g.role = (uint8_t)role;
        g.pos[0] = m.M41; g.pos[1] = m.M42; g.pos[2] = m.M43;
        HookMath::Quaternion q; HookMath::FromMatrix(&m, &q);
        g.quat[0] = q.x; g.quat[1] = q.y; g.quat[2] = q.z; g.quat[3] = q.w;
        mem::Read(hp + 0x5C, &g.hp); mem::Read(hp + 0x5E, &g.maxHp);
        const bool flagsDead = (mem::ReadOr<uint32_t>(hp + 0x60, 0) & 0x01000000u) != 0;
        const bool alive = ((bool(__cdecl*)(int))0x0133F550)((int)e);   // v1 EngineIsAlive (6591-6594)
        g.dead = (flagsDead || !alive) ? 1 : 0;
        Human* h = AIEntityHelper::GetHuman((Entity*)(uintptr_t)e);
        if (h && mem::Readable(h, 4)) {
            uint32_t bundle = 0; int32_t stage = 0;
            if (mem::Read(&h->m_Data.m_HumanDataBundle, &bundle, 4) && bundle &&
                mem::Read(&((HumanDataBundle*)(uintptr_t)bundle)->m_GroundData.m_HumanGroundStage, &stage, 4))
                g.stage = (uint8_t)stage;
            ActionComponent* ac = h->GetActionComponent();
            if (ac && mem::Readable(ac, 0x40)) {
                unsigned char mir = 0;
                const uint32_t act = (uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, 0, kLayerPrimary);
                if (act && mem::Readable((void*)(uintptr_t)act, 0x14)) {
                    g.alias = AliasOf(act);
                    uint32_t bpc = 0; int32_t layer = 0;
                    g.channel = 0xFFFF;
                    if (mem::Read(act + 0x0C, &bpc) && bpc) mem::Read(bpc + 8, &g.channel);
                    mem::Read(act + 0x10, &layer);
                    g.layer = (int8_t)(layer >= 0 && layer <= 15 ? layer : -1);
                    g.ratio = ac->GetCurrentActionRatio(0, kLayerPrimary);
                }
            }
        }
        ++n;
    }
    return n;
}

int Bodies(const float center[3], float radius, Body* out, int cap) {
    World* world = World::GetCurrentWorld();
    if (!world || cap <= 0) return 0;
    BigArrayData list;
    if (!mem::Read(&world->m_EntityManager.m_Entities, &list, sizeof(list)) || !list.m_ArrayData || list.m_Size <= 0) return 0;
    const int nobj = list.m_Size > 20000 ? 20000 : list.m_Size;
    const float r2 = radius * radius;
    int n = 0;
    for (int i = 0; i < nobj && n < cap; ++i) {
        uint32_t hc = 0, e = 0;
        if (!mem::Read((uintptr_t)list.m_ArrayData + 4u * i, &hc) || !hc || !mem::Read(hc, &e) || !e) continue;
        float p[3];
        if (!mem::Read(&((Entity*)(uintptr_t)e)->m_GlobalMatrix.M41, p, sizeof(p))) continue;
        const float dx = p[0] - center[0], dy = p[1] - center[1], dz = p[2] - center[2];
        if (dx * dx + dy * dy + dz * dz > r2) continue;
        bool skel; uint32_t bhv;
        if (!Components(e, skel, bhv) || !skel || !bhv) continue;
        out[n].ent = (void*)(uintptr_t)e;
        out[n].arch = (uint16_t)(mem::ReadOr<uint32_t>(bhv + 0x14, 0) & 0xFFFF);
        memcpy(out[n].pos, p, sizeof(p));
        ++n;
    }
    return n;
}

bool Take(void* entv) {
    bool skel; uint32_t bhv;
    if (!entv || !Components((uint32_t)(uintptr_t)entv, skel, bhv) || !bhv) return false;
    Component* c = (Component*)(uintptr_t)bhv;
    if (c->GetEnabled()) c->SetEnabled(false);                  // v1 13963-13964
    Human* h = AIEntityHelper::GetHuman((Entity*)entv);
    CharacterController* cc = h ? (CharacterController*)h->GetCharacterComponent() : nullptr;
    if (cc && mem::Readable(cc, 0x600)) cc->m_DriveEntity = false;   // v1 13972-13975
    return true;
}

void Release(void* entv) {
    bool skel; uint32_t bhv;
    if (!entv || !Components((uint32_t)(uintptr_t)entv, skel, bhv) || !bhv) return;
    Component* c = (Component*)(uintptr_t)bhv;
    if (!c->GetEnabled()) c->SetEnabled(true);                  // v1 14126-14139: the body goes back to its AI
    Human* h = AIEntityHelper::GetHuman((Entity*)entv);
    CharacterController* cc = h ? (CharacterController*)h->GetCharacterComponent() : nullptr;
    if (cc && mem::Readable(cc, 0x600)) cc->m_DriveEntity = true;
}

void Drive(void* ent, HookMath::Transform& m, bool physics) {
    if (ent) ((Entity*)ent)->SetGlobalMatrixInternal(&m, physics);
}

uint32_t CurrentAlias(void* human) {
    Human* h = (Human*)human;
    ActionComponent* ac = h ? h->GetActionComponent() : nullptr;
    if (!ac || !mem::Readable(ac, 0x40)) return 0;
    unsigned char mir = 0;
    return AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, 0, kLayerPrimary));
}

bool PlayAlias(void* human, uint32_t alias, uint16_t channel, int8_t layer, float ratio) {
    Human* h = (Human*)human;
    ActionComponent* ac = h ? h->GetActionComponent() : nullptr;
    if (!alias || layer < 0 || layer > 15 || !ac || !mem::Readable(ac, 0x40)) return false;
    unsigned char mir = 0;
    if (AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, 0, layer)) == alias) return false;   // re-forcing crashes (v1 3055)
    ac->SetTargetAction((int)alias, 0, 0, (int)channel, (int)layer);
    if (ratio > 0.0f && ratio < 1.0f) ac->SetCurrentActionRatio(ratio, 0, false, false, kLayerPrimary);
    return true;
}

}  // namespace v2::engine::npc

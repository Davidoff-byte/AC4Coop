#include "../core/finite.h"
#include "npc.h"
#include "../sync/civ_policy.h"
#include <atomic>
#include "../core/log.h"
#include "deadctx.h"
#include "../core/mem.h"
#include "scimitar/World.h"
#include "scimitar/Entity.h"
#include "scimitar/AI/AIEntityHelper.h"
#include "scimitar/AI/Human.h"
#include "scimitar/Components/ActionComponent.h"
#include "scimitar/Components/CharacterController.h"
#include "scimitar/Components/Component.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <intrin.h>

namespace v2::engine::npc {
namespace {

constexpr uint32_t kVtSkeleton = 0x01E41E58;     // v1 7957
constexpr uint32_t kVtBhvGenericNpc = 0x026E34D8;  // v1 7958: excludes BhvAssassin (player, puppet)
// [Coop] AnimalRelay: BhvAnimal (class map: vt 0x02687168, size 0x110). IDA 2026-12-13: its object init 0x00FC94C0 and
// BhvGenericNPC's 0x016A1620 both run the same base init sub_49CF90 (vt 0x01E46778) and then set their own vtable, so it
// sits in the entity's component array the same way. Accepted as the behaviour component only with SetAnimalBodies(true).
constexpr uint32_t kVtBhvAnimal = 0x02687168;
std::atomic<int> g_animalBodies{0};
// AnimalRelay diagnostics (read-only): where Scan drops an in-range entity that is an animal by role or by component.
std::atomic<uint32_t> g_aStage[7];   // 0 role 19 in range, 1 + component array, 2 + skeleton, 3 + BhvAnimal, 4 + AI, 5 named;
                                     // 6 in range with a BhvAnimal component but role != 19
constexpr uint32_t kVtNpcHealth = 0x02712F60;    // CSrvNPCHealth, v1 15202
constexpr uint32_t kVtPlayerHealth = 0x0269BBF8; // CSrvPlayerHealth (v1 src/phase1.cpp PdrPlayerLife; slot 16 0x0115ACC0, IDA)
constexpr int      kLayerPrimary = 0;
constexpr uint32_t kVtFightDataItem = 0x02695368;   // FightDataItem (class id 0x9BEDC4DB, getter sub_10A7CD0 at vt+0x14)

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
        if (vt == kVtBhvGenericNpc || (vt == kVtBhvAnimal && g_animalBodies.load(std::memory_order_relaxed))) bhv = comps[k];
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
uint32_t PlayerHealthOf(uint32_t ai) {   // HealthOf with the player's class
    uint32_t arr = 0; uint16_t n = 0;
    if (!ai || !mem::Read(ai + 0x70, &arr) || !mem::Read(ai + 0x76, &n) || !arr || !n || n > 64) return 0;
    uint32_t svcs[64];
    if (!mem::Read((const void*)(uintptr_t)arr, svcs, n * 4u)) return 0;
    for (int k = 0; k < n; ++k) if (svcs[k] && mem::ReadOr<uint32_t>(svcs[k], 0) == kVtPlayerHealth && mem::Readable((void*)(uintptr_t)svcs[k], 0x70)) return svcs[k];
    return 0;
}

// AnimalRelay, read-only: which health class an animal carries is set in data, not code. CSrvNPCHealth (vt 0x02712F60)
// derives from CSrvHealth (vt 0x02727088: the dtor 0x01A033B0 ends in 0x01BFF510, which writes the base vtable); CSrvHealth
// is also built on its own (create stub 0x01C08E30). The first 6 animals with no CSrvNPCHealth log their AI's services.
std::atomic<int> g_animalSvcLines{0};
void LogAnimalServices(uint32_t e, int kind, int role, uint32_t ai) {
    if (g_animalSvcLines.fetch_add(1, std::memory_order_relaxed) >= 6) return;
    uint32_t arr = 0; uint16_t n = 0;
    if (!mem::Read(ai + 0x70, &arr) || !mem::Read(ai + 0x76, &n) || !arr || !n || n > 64) { LOGI("[Civ] animal %08X kind %d role %d: AI %08X has no service list\n", e, kind, role, ai); return; }
    uint32_t svcs[64]; char buf[16 * 10 + 1] = {}; int at = 0, base = 0;
    if (!mem::Read((const void*)(uintptr_t)arr, svcs, n * 4u)) return;
    for (int k = 0; k < n && k < 16; ++k) {
        const uint32_t vt = svcs[k] ? mem::ReadOr<uint32_t>(svcs[k], 0) : 0;
        if (vt == 0x02727088u) ++base;
        at += snprintf(buf + at, sizeof(buf) - at, " %08X", vt);
    }
    LOGI("[Civ] animal %08X kind %d role %d: no CSrvNPCHealth; %u services, vtables%s; plain CSrvHealth %d\n", e, kind, role, (unsigned)n, buf, base);
}

}  // namespace

bool IsFighterRole(int role) {
    switch (role) { case 1: case 3: case 5: case 6: case 15: case 16: case 17: case 23: case 25: case 28: return true; default: return false; }
}

bool BhvAi(void* ent, uint32_t& bhv, uint32_t& ai) {
    bool skel = false; bhv = 0; ai = 0;
    if (!ent || !Components((uint32_t)(uintptr_t)ent, skel, bhv) || !bhv) return false;
    ai = mem::ReadOr<uint32_t>(bhv + 0x1C, 0);
    return true;
}

void* HumanOf(void* ent) { return ent ? (void*)AIEntityHelper::GetHuman((Entity*)ent) : nullptr; }

uint32_t HandleOf(void* ent) {
    uint32_t h = 0;
    if (!ent || !mem::Read((uintptr_t)ent + 0xC8, &h) || !h || h == 0x04DD5F8Cu) return 0;   // 0x04DD5F8C: the empty container
    return mem::HandleObject((const void*)(uintptr_t)h) == ent ? h : 0;
}
bool StillIs(uint32_t handle, void* ent) {
    return handle && ent && mem::HandleObject((const void*)(uintptr_t)handle) == ent && HandleOf(ent) == handle;
}

bool Alive(void* ent) { return HandleOf(ent) != 0 && mem::ReadOr<uint32_t>((uintptr_t)ent + 0x60, 0) != 0; }

uint16_t ArchOf(void* ent) {   // pure reads (the component walk Scan / Bodies use)
    bool skel = false; uint32_t bhv = 0;
    if (!ent || !Components((uint32_t)(uintptr_t)ent, skel, bhv) || !bhv) return 0;
    return (uint16_t)(mem::ReadOr<uint32_t>(bhv + 0x14, 0) & 0xFFFF);
}

int FighterType(void* ent) {   // pure reads; IDA SP 1.05, 2026-12-05 (agent a5a4ee95: FightDataItem property table)
    bool skel = false; uint32_t bhv = 0;
    if (!ent || !Components((uint32_t)(uintptr_t)ent, skel, bhv) || !bhv) return -2;
    const uint32_t ai = mem::ReadOr<uint32_t>(bhv + 0x1C, 0);              // AIComponent::EntityAI (0x6F5F88)
    if (!ai || !mem::Readable((void*)(uintptr_t)ai, 0x64)) return -3;
    const uint32_t arr = mem::ReadOr<uint32_t>(ai + 0x5C, 0);             // EntityDataItem[] (0x133BC08)
    const uint16_t n = mem::ReadOr<uint16_t>(ai + 0x62, 0);               // its count (0x133BC0C)
    if (!arr || !n || n > 64) return -4;
    uint32_t it[64];
    if (!mem::Read((const void*)(uintptr_t)arr, it, n * 4u)) return -4;
    for (int i = 0; i < n; ++i) {
        if (!it[i] || mem::ReadOr<uint32_t>(it[i], 0) != kVtFightDataItem) continue;
        if (!mem::Readable((void*)(uintptr_t)it[i], 0x70)) return -5;    // class size 0x70 (ctor sub_10DF7B0)
        const int32_t t = mem::ReadOr<int32_t>(it[i] + 0x3C, -1);          // FSRFighterType (property 0xEA670FAC)
        return (t >= 0 && t <= 11) ? t : -6;
    }
    return -7;
}

bool AwarenessOf(void* ent, Aware& out) {   // pure reads; v1 ops/tools/guardwatch.py and X2 round 3 (2026-11-10)
    out = Aware{};
    bool skel = false; uint32_t bhv = 0;
    if (!ent || !Components((uint32_t)(uintptr_t)ent, skel, bhv) || !bhv) return false;
    if (!mem::Read(bhv + 0x7C, &out.s7c) || !mem::Read(bhv + 0x7E, &out.s7e)) return false;
    const uint32_t ai = mem::ReadOr<uint32_t>(bhv + 0x1C, 0);
    out.react = ai ? mem::ReadOr<uint32_t>(ai + 0xA0, 0xFFFFFFFFu) : 0xFFFFFFFFu;
    return true;
}

bool Position(void* ent, float out[3]) { return ent && mem::Read(&((Entity*)ent)->m_GlobalMatrix.M41, out, 12); }
bool Facing(void* ent, float out[2]) { return ent && mem::Read(&((Entity*)ent)->m_GlobalMatrix.M21, out, 8); }

void SetAnimalBodies(bool on) { g_animalBodies.store(on ? 1 : 0); }
int CountRole(int role, const float c[3], float* nearestM, float* nearestPos) {   // read-only, every entity of the world (no range): diagnostics
    if (nearestM) *nearestM = -1.0f;
    World* world = World::GetCurrentWorld();
    if (!world) return 0;
    BigArrayData list;
    if (!mem::Read(&world->m_EntityManager.m_Entities, &list, sizeof(list)) || !list.m_ArrayData || list.m_Size <= 0) return 0;
    const int nobj = list.m_Size > 20000 ? 20000 : list.m_Size;
    int n = 0; float best = -1.0f;
    for (int i = 0; i < nobj; ++i) {
        uint32_t hc = 0, e = 0, kr = 0;
        if (!mem::Read((uintptr_t)list.m_ArrayData + 4u * i, &hc) || !hc || !mem::Read(hc, &e) || !e || !mem::Read(e + 0x9C, &kr)) continue;
        if ((int)((kr >> 3) & 0x3Fu) != role) continue;
        ++n;
        float p[3];
        if (c && mem::Read(&((Entity*)(uintptr_t)e)->m_GlobalMatrix.M41, p, 12)) {
            const float d = sqrtf((p[0] - c[0]) * (p[0] - c[0]) + (p[1] - c[1]) * (p[1] - c[1]) + (p[2] - c[2]) * (p[2] - c[2]));
            if (best < 0 || d < best) { best = d; if (nearestPos) memcpy(nearestPos, p, sizeof(p)); }
        }
    }
    if (nearestM) *nearestM = best;
    return n;
}
float LaneExtent(bool civilians, bool animals, const float c[3], int* count) {   // read-only, every world entity
    if (count) *count = 0;
    World* world = World::GetCurrentWorld();
    if (!world || !c) return -1.0f;
    BigArrayData list;
    if (!mem::Read(&world->m_EntityManager.m_Entities, &list, sizeof(list)) || !list.m_ArrayData || list.m_Size <= 0) return -1.0f;
    const int nobj = list.m_Size > 20000 ? 20000 : list.m_Size;
    float best = -1.0f; int n = 0;
    for (int i = 0; i < nobj; ++i) {
        uint32_t hc = 0, e = 0, kr = 0;
        if (!mem::Read((uintptr_t)list.m_ArrayData + 4u * i, &hc) || !hc || !mem::Read(hc, &e) || !e || !mem::Read(e + 0x9C, &kr)) continue;
        if (!civ::IsRelayedRole((int)((kr >> 3) & 0x3Fu), civilians, animals)) continue;
        float p[3];
        if (!mem::Read(&((Entity*)(uintptr_t)e)->m_GlobalMatrix.M41, p, 12)) continue;
        ++n;
        const float d = sqrtf(civ::Dist2(p, c));
        if (d > best) best = d;
    }
    if (count) *count = n;
    return best;
}
void AnimalScanStages(uint32_t out[7]) { for (int i = 0; i < 7; ++i) out[i] = g_aStage[i].load(std::memory_order_relaxed); }

int Scan(const float (*centers)[3], int nCenters, float radius, bool fightersOnly, Guard* out, int cap, bool courtesans, bool civilians, bool animals) {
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
        uint32_t kr = 0;
        if (!mem::Read(e + 0x9C, &kr)) continue;
        const int kind = (int)(kr & 7u), role = (int)((kr >> 3) & 0x3Fu);
        const bool animal = animals && civ::IsAnimalRole(role);   // any kind (sub_1650D50 0x01650D50 tests kind 2, role 19)
        if (animal) g_aStage[0].fetch_add(1, std::memory_order_relaxed);
        bool skel; uint32_t bhv;
        const bool comps = Components(e, skel, bhv);
        if (animals) {
            if (animal && comps) { g_aStage[1].fetch_add(1, std::memory_order_relaxed); if (skel) g_aStage[2].fetch_add(1, std::memory_order_relaxed); if (skel && bhv) g_aStage[3].fetch_add(1, std::memory_order_relaxed); }
            if (!animal && comps && bhv && mem::ReadOr<uint32_t>(bhv, 0) == kVtBhvAnimal) g_aStage[6].fetch_add(1, std::memory_order_relaxed);
        }
        if (!comps || !skel || !bhv) continue;
        if (fightersOnly && !animal && !((kind == 2 || kind == 3) && (IsFighterRole(role) || (courtesans && role == 4) || (civilians && civ::IsCivilianRole(role))))) continue;
        const uint32_t ai = (uint32_t)(uintptr_t)AIEntityHelper::GetEntityAI((Entity*)(uintptr_t)e);
        if (!ai || !mem::Readable((void*)(uintptr_t)ai, 0xC0)) continue;
        if (animal) g_aStage[4].fetch_add(1, std::memory_order_relaxed);
        const uint32_t hp = HealthOf(ai);
        if (!hp && !animal) continue;   // AnimalRelay: an animal may have no CSrvNPCHealth (UNVERIFIED); then hp reads 0
        if (!hp) LogAnimalServices(e, kind, role, ai);
        Guard& g = out[n];
        memset(&g, 0, sizeof(g));
        g.ent = (void*)(uintptr_t)e;
        mem::Read(hc + 0x0C, &g.objId);
        g.arch = (uint16_t)(mem::ReadOr<uint32_t>(bhv + 0x14, 0) & 0xFFFF);
        g.kind = (uint8_t)kind; g.role = (uint8_t)role;
        g.pos[0] = m.M41; g.pos[1] = m.M42; g.pos[2] = m.M43;
        HookMath::Quaternion q; HookMath::FromMatrix(&m, &q);
        g.quat[0] = q.x; g.quat[1] = q.y; g.quat[2] = q.z; g.quat[3] = q.w;
        if (hp) { mem::Read(hp + 0x5C, &g.hp); mem::Read(hp + 0x5E, &g.maxHp); }
        const bool flagsDead = hp && (mem::ReadOr<uint32_t>(hp + 0x60, 0) & 0x01000000u) != 0;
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
        if (animal) g_aStage[5].fetch_add(1, std::memory_order_relaxed);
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
    if (ent && finite::WriteOk("npc::Drive", ent, m)) ((Entity*)ent)->SetGlobalMatrixInternal(&m, physics);
}

uint32_t CurrentAlias(void* human) {
    Human* h = (Human*)human;
    ActionComponent* ac = h ? h->GetActionComponent() : nullptr;
    if (!ac || !mem::Readable(ac, 0x40)) return 0;
    unsigned char mir = 0;
    return AliasOf((uint32_t)(uintptr_t)ac->GetCurrentAction(&mir, 0, kLayerPrimary));
}

float CurrentRatio(void* human) {
    Human* h = (Human*)human;
    ActionComponent* ac = h ? h->GetActionComponent() : nullptr;
    if (!ac || !mem::Readable(ac, 0x40)) return -1.0f;
    return ac->GetCurrentActionRatio(0, kLayerPrimary);
}

void Freeze(void* human) {
    Human* h = (Human*)human;
    ActionComponent* ac = h ? h->GetActionComponent() : nullptr;
    if (!ac || !mem::Readable(ac, 0x40)) return;
    ac->SetTimeScalePersistence(4, 0, kLayerPrimary);   // ACTPERSIST_ALWAYS
    ac->SetTimeScale(0.0f, 0, kLayerPrimary, false);
}

void SetRatio(void* human, float ratio) {   // the current action of the primary layer jumps to ratio (0-1)
    Human* h = (Human*)human;
    ActionComponent* ac = h ? h->GetActionComponent() : nullptr;
    if (!ac || !mem::Readable(ac, 0x40) || !(ratio > 0.0f && ratio < 1.0f)) return;
    ac->SetCurrentActionRatio(ratio, 0, false, false, kLayerPrimary);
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

// ---- health, kills, damage (phase 3b) ------------------------------------------------------------------------------
#include "../core/hooks.h"
#include "deadhold.h"
#include <atomic>

namespace v2::engine::npc {
namespace {
thread_local int t_relay = 0;   // our own SetLife calls: the life hook lets them through
LifeFilter g_lifeFilter = nullptr;
typedef int(__fastcall* SetLife_t)(void* svc, void* edx, int value);
SetLife_t g_origSetLife = nullptr;
int __fastcall MySetLife(void* svc, void* edx, int value) {
    // CSrvNPCHealth::SetLife 0x019FB4C0 (__thiscall svc, int life; retn 4). Blocked: return the value, change nothing
    // (v1 OwnerDamageDetour: mov eax,[esp+4]; ret 4).
    if (!t_relay && g_lifeFilter && g_lifeFilter((uint32_t)(uintptr_t)svc, value)) return value;
    return g_origSetLife(svc, edx, value);
}
int SetLifeRelay(uint32_t svc, int value) {
    t_relay = 1;
    const int rc = ((int(__thiscall*)(void*, int))0x019FB4C0)((void*)(uintptr_t)svc, value);
    t_relay = 0;
    return rc;
}
}  // namespace

uint32_t HealthService(void* ent) {
    if (!ent) return 0;
    return HealthOf((uint32_t)(uintptr_t)AIEntityHelper::GetEntityAI((Entity*)ent));
}
uint32_t PlayerHealthService(void* ent) {
    if (!ent) return 0;
    return PlayerHealthOf((uint32_t)(uintptr_t)AIEntityHelper::GetEntityAI((Entity*)ent));
}
int Life(uint32_t svc) { int16_t v = -1; return svc && mem::Read(svc + 0x5C, &v) ? (int)v : -1; }
int MaxLife(uint32_t svc) { int16_t v = 0; return svc && mem::Read(svc + 0x5E, &v) ? (int)v : 0; }

bool InstallLifeHook(LifeFilter filter) {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    g_lifeFilter = filter;
    static const uint8_t kPrologue[6] = { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0xF1 };   // push ebp; mov ebp,esp; push esi; mov esi,ecx (v1 11122)
    s_done = hooks::FunctionHook("npc", "SetLife", 0x019FB4C0, kPrologue, sizeof(kPrologue), (void*)&MySetLife,
                                 (void**)&g_origSetLife) ? 1 : 0;
    return s_done == 1;
}

bool SetLifeOwned(uint32_t svc, int value) {
    if (!svc) return false;
    SetLifeRelay(svc, value);
    return true;
}

void SetLifeLikeCombat(uint32_t svc, int value) {
    if (svc) ((int(__thiscall*)(void*, int))0x019FB4C0)((void*)(uintptr_t)svc, value);
}

int Die(void* entv) {
    Human* h = entv ? AIEntityHelper::GetHuman((Entity*)entv) : nullptr;
    if (!h || !mem::Readable(h, 0x120)) return -3;
    void* i99 = ((void*(__thiscall*)(void*, int))0x0169A120)(h, 99);
    if (!i99) return -1;
    if (!(((uint8_t(__thiscall*)(void*, int))0x01D281B0)(i99, 0))) return -2;
    return ((uint8_t(__thiscall*)(void*, int, int))0x01D7A930)(i99, 0, 0) ? 1 : 0;
}

// ---- DeadContext (ReplicaDieContext) --------------------------------------------------------------------------------
// The AI-context calls are Kamzik's (AC4BFCommunityPatches, sdk/AC4/Scimitar/Entity/AI/AIActor.cpp; krys has permission
// to use it): EnterContext 0x0052DFF0 (thiscall(actor, id), retn 4), ExitCurrentContext 0x0052C330 (thiscall(actor)),
// GetCurrentContextID 0x0052C2E0 (thiscall(actor, track), retn 4). The rest is the engine's own Die sequence
// (sub_1D6FBA0 at 0x01D6FC72, IDA SP 2026-12-13), with the Dead chart's entry parameter 0 instead of 1. See deadctx.h.
int DeadContext(void* entv, int* ctxId) {
    if (ctxId) *ctxId = -1;
    Human* h = entv ? AIEntityHelper::GetHuman((Entity*)entv) : nullptr;
    deadctx::Ground g;
    g.human = (h && mem::Readable(h, 0x748)) ? (uintptr_t)h : 0;
    if (!g.human) return deadctx::kNoHuman;
    uint32_t hg = 0, fsm = 0, path = 0, cur = 0, own = 0, act = 0;
    if (mem::Read(g.human + 0x720, &hg) && hg && mem::Vtable((void*)(uintptr_t)hg) == 0x026E8AE8u &&
        mem::Read(hg + 0xA0, &fsm) && fsm && mem::Readable((void*)(uintptr_t)fsm, 0x124) && mem::Read(fsm + 0x118, &path) && path) {
        g.ground = hg; g.fsm = fsm; g.path = path;
    }
    uint8_t track = 0;
    if (mem::Read(g.human + 0x100, &track) && track < 5) mem::Read(g.human + 8 + 48u * track + 0x14, &cur);
    g.current = cur;
    if (ctxId && track < 5) *ctxId = ((int(__thiscall*)(void*, int))0x0052C2E0)(h, track);   // GetCurrentContextID (read only)
    if (g.fsm && mem::Read(g.fsm, &own) && own && mem::Read(own + 4, &act)) g.fsmActor = act;
    if (g.path) { mem::Read(g.path + 2, &g.kind); mem::Read(g.path + 6, &g.state); }
    int rc = deadctx::CheckGround(g);
    if (rc) return rc;
    // stage 2: the Dead context (GetContextByID through the track owner, as sub_1B256F0 does; creates it if missing)
    deadctx::Dead d;
    d.ctx = (uintptr_t)((void*(__thiscall*)(void*, int))0x0052C360)(h, 19);
    uint32_t dfsm = 0, slot = 0;
    if (d.ctx && mem::Read(d.ctx + 0x14, &dfsm) && dfsm && mem::Readable((void*)(uintptr_t)dfsm, 0x68)) {
        d.fsm = dfsm;
        mem::Read(dfsm + 0x64, &slot);
        d.slot = slot;
    }
    rc = deadctx::CheckDead(d);
    if (rc) return rc;
    // stage 3: CanDie, as the engine (and npc::Die) does before Die: the Die interface is HumanGround+0x28 (HumanGround
    // vt[8] 0x01CB8EB0, id 99 -> this+40), whose +0x78 is the chart (== HG+0xA0, read above). Kind 2, state != 135:
    // sub_1D03E50 only adds 14 to the requested set fsm+0x100 (0x01D03EB1) and answers 2. Then Die's own check.
    void* i99 = ((void*(__thiscall*)(void*, int))0x0169A120)(h, 99);
    const bool canDie = i99 == (void*)(uintptr_t)(g.ground + 0x28) &&
                        ((uint8_t(__thiscall*)(void*, int))0x01D281B0)(i99, 0) != 0;
    int t = 14;
    const bool t14 = canDie && ((char(__thiscall*)(void*, int*))0x015DFE50)((void*)(g.fsm + 0x100), &t) != 0;
    rc = deadctx::CheckRequested(canDie, t14);
    if (rc) return rc;
    // the engine's sequence from here (0x01D6FC72): nothing below refuses; sub_59AA90 clears the requested set (our 14)
    ((void(__thiscall*)(void*))0x0059AA90)((void*)(g.fsm + 0xE0));
    ((void(__thiscall*)(void*))0x0052C330)(h);                         // ExitCurrentContext (Ground)
    volatile int32_t* p = (volatile int32_t*)d.slot;                   // sub_13949F0 / sub_1394A10, value 0 (state 2)
    p[0] = -11; p[0] = 0; p[2] = 0x01426100; p[1] = 0;                 // [2] = nullsub_26, [1] = no ragdoll parameter
    ((int(__thiscall*)(void*, int))0x01D659D0)((void*)g.fsm, 663);     // Ground teardown sub_1D621D0 + EnterContext(663-644 = 19)
    const int now = ((int(__thiscall*)(void*, int))0x0052C2E0)(h, track);
    if (ctxId) *ctxId = now;
    return now == 19 ? deadctx::kEntered : deadctx::kRanNotDead;
}

// ---- DeadHold (ReplicaDieHold) ---------------------------------------------------------------------------------------
namespace {
deadhold::Table<64> g_hold;
std::atomic<uint32_t> g_holdAdds{0}, g_holdBlocked{0}, g_holdStale{0}, g_holdFull{0};
bool HoldValid(uintptr_t ent, uint32_t handle) { return StillIs(handle, (void*)ent); }
bool HoldRefuses(void* ac, uint32_t alias) {
    const deadhold::Verdict v = g_hold.Decide((uintptr_t)ac, alias, g_ourActionCall > 0, &HoldValid);
    if (v == deadhold::Verdict::Block) { g_holdBlocked.fetch_add(1, std::memory_order_relaxed); return true; }
    if (v == deadhold::Verdict::Stale) g_holdStale.fetch_add(1, std::memory_order_relaxed);
    return false;
}
// 0x0065DCB0: __thiscall(ac, alias, flags, params, channel, layer, a7), retn 18h (IDA SP 2026-12-13)
typedef int(__fastcall* ReqAlias_t)(void* ac, void* edx, int alias, int a3, int a4, int a5, int a6, int a7);
ReqAlias_t g_origReqAlias = nullptr;
int __fastcall MyReqAlias(void* ac, void* edx, int alias, int a3, int a4, int a5, int a6, int a7) {
    if (HoldRefuses(ac, (uint32_t)alias)) return 0;
    return g_origReqAlias(ac, edx, alias, a3, a4, a5, a6, a7);
}
// 0x0065DC80: __thiscall(ac, action, flags, params, channel, layer) -> sub_658CA0(..., 0), retn 14h; alias = action +8
typedef int(__fastcall* ReqAction_t)(void* ac, void* edx, void* action, int a3, int a4, int a5, int a6);
ReqAction_t g_origReqAction = nullptr;
int __fastcall MyReqAction(void* ac, void* edx, void* action, int a3, int a4, int a5, int a6) {
    if (g_hold.Count() && HoldRefuses(ac, AliasOf((uint32_t)(uintptr_t)action))) return 0;
    return g_origReqAction(ac, edx, action, a3, a4, a5, a6);
}
void* ActionOf(void* ent) {
    Human* h = ent ? AIEntityHelper::GetHuman((Entity*)ent) : nullptr;
    ActionComponent* ac = h && mem::Readable(h, 0x120) ? h->GetActionComponent() : nullptr;
    return ac && mem::Readable(ac, 0x40) ? (void*)ac : nullptr;
}
}  // namespace

bool InstallActionHold() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kAlias[6]  = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C };   // push ebp; mov ebp,esp; sub esp,0Ch
    static const uint8_t kAction[6] = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x18 };   // push ebp; mov ebp,esp; mov eax,[ebp+18h]
    const bool a = hooks::FunctionHook("npc", "ActionRequestAlias", 0x0065DCB0, kAlias, sizeof(kAlias), (void*)&MyReqAlias, (void**)&g_origReqAlias);
    const bool b = a && hooks::FunctionHook("npc", "ActionRequestObject", 0x0065DC80, kAction, sizeof(kAction), (void*)&MyReqAction, (void**)&g_origReqAction);
    s_done = (a && b) ? 1 : 0;
    return s_done == 1;
}
bool HoldDead(void* ent, uint32_t handle, uintptr_t* acOut) {
    void* ac = ActionOf(ent);
    if (acOut) *acOut = 0;
    if (!ac) return false;
    if (!g_hold.Add((uintptr_t)ac, (uintptr_t)ent, handle)) { g_holdFull.fetch_add(1, std::memory_order_relaxed); return false; }
    g_holdAdds.fetch_add(1, std::memory_order_relaxed);
    if (acOut) *acOut = (uintptr_t)ac;
    return true;
}
void UnholdAc(uintptr_t ac) { g_hold.Remove(ac); }
HoldStats HoldCounters() { return HoldStats{ g_holdAdds.load(), g_holdBlocked.load(), g_holdStale.load(), g_holdFull.load() }; }
bool HoldBlocked(uintptr_t ac, uint32_t& count, uint32_t& lastAlias) {
    count = 0; lastAlias = 0;
    return ac && g_hold.Blocked(ac, count, lastAlias);
}

bool Kill(void* entv, bool playClip) {
    // v1 KillGuardEntityInner (phase1.cpp:15980-16078) without the peer notify.
    Entity* e = (Entity*)entv;
    if (!e) return false;
    const uint32_t ai = (uint32_t)(uintptr_t)AIEntityHelper::GetEntityAI(e);
    const uint32_t hp = HealthOf(ai);
    if (!hp || !ai || !mem::Readable((void*)(uintptr_t)ai, 0xC0)) return false;
    SetLifeRelay(hp, -1);                                                          // the engine's own death write
    _InterlockedOr((volatile long*)(uintptr_t)(hp + 0x60), (long)0x01000000);      // v1 WR-16
    const uint32_t svc = ((uint32_t(__cdecl*)(int))0x010EF8C0)((int)(uintptr_t)e);   // combat is-alive service
    if (svc && mem::Readable((void*)(uintptr_t)svc, 0x20)) *(volatile uint32_t*)(uintptr_t)(svc + 4) |= 0x1000u;
    *(volatile uint8_t*)(uintptr_t)(ai + 0x8C) = 1;                                // AI-side stop (v1: not the combat flag)
    Human* h = AIEntityHelper::GetHuman(e);
    if (h && mem::Readable(h, 4)) {
        ActionComponent* ac = h->GetActionComponent();
        if (playClip && ac && mem::Readable(ac, 0x40)) ac->SetTargetAction((int)1818493434u, 0, 0, 0xFFFF, kLayerPrimary);   // recorded death clip
        CharacterController* cc = (CharacterController*)h->GetCharacterComponent();
        if (cc && mem::Readable(cc, 0x600)) ((char(__thiscall*)(void*, int))0x00636480)((void*)&cc->m_FilterInfo, 0x28);   // collision Disabled
    }
    return Life(hp) == (int)(int16_t)0xFFFF;
}

}  // namespace v2::engine::npc

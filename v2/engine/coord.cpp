#include "coord.h"
#include "../core/mem.h"
#include "scimitar/World.h"
#include "scimitar/Entity.h"

namespace v2::engine::coord {
namespace {
constexpr uint32_t kVtCoordComponent = 0x01E6D9B0;   // GameplayCoordinatorComponent (known.py, desc 0x027AFEF0)
}

int Collect(Logic* out, int cap, uint32_t onlyVt) {
    World* world = World::GetCurrentWorld();
    if (!world || cap <= 0) return 0;
    BigArrayData list;
    if (!mem::Read(&world->m_EntityManager.m_Entities, &list, sizeof(list)) || !list.m_ArrayData || list.m_Size <= 0) return 0;
    const int nobj = list.m_Size > 20000 ? 20000 : list.m_Size;
    int n = 0;
    for (int i = 0; i < nobj && n < cap; ++i) {
        uint32_t hc = 0, e = 0;
        if (!mem::Read((uintptr_t)list.m_ArrayData + 4u * i, &hc) || !hc || !mem::Read(hc, &e) || !e) continue;
        uint16_t nc = 0; uint32_t data = 0;
        if (!mem::Read(e + 0x66, &nc) || nc < 1 || nc > 96 || !mem::Read(e + 0x60, &data) || !data) continue;
        uint32_t comps[96];
        if (!mem::Read((const void*)(uintptr_t)data, comps, nc * 4u)) continue;
        for (int k = 0; k < nc && n < cap; ++k) {
            if (!comps[k] || mem::ReadOr<uint32_t>(comps[k], 0) != kVtCoordComponent) continue;
            const uint32_t co = mem::ReadOr<uint32_t>(comps[k] + 0x60, 0);
            const uint32_t lg = co ? mem::ReadOr<uint32_t>(co + 0x64, 0) : 0;
            const uint32_t vt = lg ? mem::ReadOr<uint32_t>(lg, 0) : 0;
            if (!vt || (onlyVt && vt != onlyVt)) continue;
            Logic& l = out[n++];
            l.ent = (void*)(uintptr_t)e; l.logic = (void*)(uintptr_t)lg; l.vt = vt;
            l.pos[0] = l.pos[1] = l.pos[2] = 0.0f;
            mem::Read(&((Entity*)(uintptr_t)e)->m_GlobalMatrix.M41, l.pos, sizeof(l.pos));
        }
    }
    return n;
}

int Members(Member* out, int cap) {
    Logic L[32];
    const int ng = Collect(L, 32, kVtGroupManipulation);
    int n = 0;
    for (int i = 0; i < ng && n < cap; ++i) {
        const uint32_t lg = (uint32_t)(uintptr_t)L[i].logic;
        const uint32_t arr = mem::ReadOr<uint32_t>(lg + 0x198, 0);
        const uint16_t cnt = mem::ReadOr<uint16_t>(lg + 0x19E, 0);
        if (!arr || !cnt || cnt > 16) continue;
        for (int j = 0; j < cnt && n < cap; ++j) {
            const uint32_t hc = mem::ReadOr<uint32_t>(arr + 8u * j, 0);
            const uint32_t e = hc ? mem::ReadOr<uint32_t>(hc, 0) : 0;
            if (!e) continue;
            out[n].ent = (void*)(uintptr_t)e;
            out[n].spot[0] = L[i].pos[0]; out[n].spot[1] = L[i].pos[1]; out[n].spot[2] = L[i].pos[2];
            ++n;
        }
    }
    return n;
}

}  // namespace v2::engine::coord

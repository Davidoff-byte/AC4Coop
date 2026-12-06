#include "gear.h"
#include "../core/crash_ctx.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "scimitar/World.h"
#include "scimitar/Entity.h"
#include "Hook.h"

#include <cmath>

namespace v2::engine::gear {
namespace {

constexpr uint32_t kSkeletonVt = 0x01E41E58;   // SkeletonComponent (ops/evidence/class-info-map.tsv)
constexpr uint32_t kHierLocal = 0x00, kHierOwner = 0x40, kHierKind = 0x50, kHierFather = 0x58, kHierBone = 0x5C;

// The SkeletonComponent of an entity: its component array (+0x60, u16 count +0x66), first one with that vtable.
uint32_t SkeletonOf(uint32_t ent) {
    uint32_t arr = 0; uint16_t n = 0;
    if (!mem::Read(ent + 0x60, &arr) || !arr || !mem::Read(ent + 0x66, &n) || n > 96) return 0;
    for (uint16_t i = 0; i < n; ++i) {
        uint32_t c = 0;
        if (mem::Read(arr + 4u * i, &c) && c && mem::Vtable((void*)(uintptr_t)c) == kSkeletonVt) return c;
    }
    return 0;
}

bool BoneWorld(uint32_t skel, uint8_t bone, HookMath::Transform& out) {
    uint32_t pose = 0; uint8_t f = 0;
    if (!skel || !mem::Read(skel + 0x138, &pose) || !pose || !mem::Read(skel + 0x335, &f)) return false;
    // bit 0x20: the pose is stale. The engine's own reader (sub_4A1C90) then runs the skeleton's on-demand refresh
    // sub_43ACE0 thiscall(skeleton, char 0, int 0), retn 8: under the skeleton's critical section (+0x104) it rebuilds the
    // pose and clears the bit (play68: without it 90 % of the puppet's ticks found the bit set and skipped the drive).
    if (f & 0x20) Hook::CallClassMethod<void, void*, char, int>(0x0043ACE0, (void*)(uintptr_t)skel, 0, 0);
    alignas(16) HookMath::Transform m;
    Hook::CallClassMethod<void, void*, int, void*>(0x0075A3D0, (void*)(uintptr_t)pose, (int)bone, &m);
    out = m;
    return std::isfinite(out.M41) && std::isfinite(out.M42) && std::isfinite(out.M43);
}

float Dist(const HookMath::Transform& a, const HookMath::Transform& b) {
    const float dx = a.M41 - b.M41, dy = a.M42 - b.M42, dz = a.M43 - b.M43;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

}  // namespace

bool BoneOf(void* ent, uint8_t bone, HookMath::Transform& out) {
    return BoneWorld(SkeletonOf((uint32_t)(uintptr_t)ent), bone, out);
}

int Attach(void* puppet, Set& s) {
    World* world = World::GetCurrentWorld();
    Entity* player = world ? world->GetPlayer() : nullptr;
    const uint32_t pskel = player ? SkeletonOf((uint32_t)(uintptr_t)player) : 0;
    if (!pskel || !SkeletonOf((uint32_t)(uintptr_t)puppet)) return -1;
    BigArrayData list;
    if (!mem::Read(&world->m_EntityManager.m_Entities, &list, sizeof(list)) || !list.m_ArrayData || list.m_Size <= 0) return -1;
    const int nobj = list.m_Size > 30000 ? 30000 : list.m_Size;
    uint32_t src[kMax] = {}; int ns = 0;
    for (int i = 0; i < nobj && ns < kMax; ++i) {
        uint32_t hc = 0, e = 0, hier = 0, kind = 0, fh = 0;
        if (!mem::Read((uintptr_t)list.m_ArrayData + 4u * i, &hc) || !hc || !mem::Read(hc, &e) || !e) continue;
        if (e == (uint32_t)(uintptr_t)player || e == (uint32_t)(uintptr_t)puppet) continue;
        if (!mem::Read(e + 0x8, &hier) || !hier || !mem::Read(hier + kHierKind, &kind) || kind != 2) continue;
        if (!mem::Read(hier + kHierFather, &fh) || !fh || (uint32_t)(uintptr_t)mem::HandleObject((void*)(uintptr_t)fh) != pskel) continue;
        uint32_t owner = 0;
        if (!mem::Read(hier + kHierOwner, &owner) || owner != e) continue;
        src[ns++] = e;
    }
    for (int k = 0; k < ns; ++k) {
        const uint32_t e = src[k];
        uint32_t hier = 0; uint8_t bone = 0; HookMath::Transform local, global, bw;
        if (!mem::Read(e + 0x8, &hier) || !mem::Read(hier + kHierBone, &bone) || !mem::Read(hier + kHierLocal, &local) ||
            !mem::Read(e + 0x10, &global))
            continue;
        // self-check (the oracle for the math): local x bone must land on the weapon's own global matrix
        float err = -1.0f, alt = -1.0f;
        if (BoneWorld(pskel, bone, bw)) { err = Dist(HookMath::Multiply(local, bw), global); alt = Dist(HookMath::Multiply(bw, local), global); }
        CrashCtx::Crumb("gear clone", e, bone);
        void* out = nullptr;
        Hook::CallClassMethod<int, void*, void**>(0x00527BA0, (void*)(uintptr_t)e, &out);
        uint32_t ch = 0;
        if (!out || !mem::Read((uintptr_t)out + 0x8, &ch) || !ch) {
            LOGW("[Gear] source %08X (bone %u): the instantiate gave no entity\n", e, bone);
            continue;
        }
        *(uint32_t*)(uintptr_t)(ch + kHierKind) = 0;   // the clone's father kind: none (no engine pull/push to the player)
        world->AddEntity((Entity*)out);                   // deferred by the engine to the next frame
        s.clone[s.n] = out; s.bone[s.n] = bone; s.local[s.n] = local; ++s.n;
        LOGI("[Gear] source %08X bone %u -> clone %p; self-check local x bone %.3f m (bone x local %.3f m)\n", e, bone, out, err, alt);
    }
    return s.n;
}

int Drive(void* puppet, const Set& s) {
    const uint32_t skel = SkeletonOf((uint32_t)(uintptr_t)puppet);
    int w = 0;
    for (int k = 0; k < s.n; ++k) {
        if (!s.clone[k]) continue;
        HookMath::Transform bw;
        if (!BoneWorld(skel, s.bone[k], bw)) continue;
        HookMath::Transform g = HookMath::Multiply(s.local[k], bw);
        ((Entity*)s.clone[k])->SetGlobalMatrixInternal(&g, false);
        ++w;
    }
    return w;
}

void Release(Set& s, bool engineFreed) {
    World* world = engineFreed ? nullptr : World::GetCurrentWorld();
    for (int k = 0; k < s.n; ++k) {
        if (s.clone[k] && world) world->RemoveEntity((Entity*)s.clone[k]);
        s.clone[k] = nullptr;
    }
    s.n = 0;
}

}  // namespace v2::engine::gear

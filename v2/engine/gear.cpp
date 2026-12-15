#include "../core/finite.h"
#include "gear.h"
#include "../core/crash_ctx.h"
#include "../core/log.h"
#include "../core/config.h"
#include <cstdio>
#include "../core/mem.h"
#include "ship.h"
#include "puppet.h"
#include "scimitar/World.h"
#include "scimitar/Entity.h"
#include "Hook.h"

#include <atomic>
#include <cmath>
#include <cstring>

namespace v2::engine::gear {
namespace {

constexpr uint32_t kSkeletonVt = 0x01E41E58;   // SkeletonComponent (ops/evidence/class-info-map.tsv)
constexpr uint32_t kWeaponVt = 0x027106A8;     // WeaponComponent (class-info-map.tsv, size 0x80); WeaponType u32 at +0x30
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

// The WeaponType of an entity's WeaponComponent (+0x30), or -1.
int WeaponTypeOf(uint32_t ent) {
    uint32_t arr = 0; uint16_t n = 0;
    if (!ent || !mem::Read(ent + 0x60, &arr) || !arr || !mem::Read(ent + 0x66, &n) || n > 96) return -1;
    for (uint16_t i = 0; i < n; ++i) {
        uint32_t c = 0, t = 0;
        if (mem::Read(arr + 4u * i, &c) && c && mem::Vtable((void*)(uintptr_t)c) == kWeaponVt && mem::Read(c + 0x30, &t))
            return t < 256 ? (int)t : -1;
    }
    return -1;
}

// [Coop] PuppetWeaponItems: the object id of an entity's WeaponComponent ItemSettings handle (+0x38, the reflection record
// of WeaponComponent at 0x2A5DExx: Handle<InventoryItemSettings>, released as a strong handle by the dtor sub_19E16E0;
// container +0xC lo / +0x10 hi), 0 when none. Pure reads. IDA 2026-12-13; UNVERIFIED live that the id is the same item
// on both copies (a data object, not a minted 0xF000xxxx clone id): the [GearItem] measurement decides.
uint64_t ItemIdOfEnt(uint32_t ent) {
    uint32_t arr = 0; uint16_t n = 0;
    if (!ent || !mem::Read(ent + 0x60, &arr) || !arr || !mem::Read(ent + 0x66, &n) || n > 96) return 0;
    for (uint16_t i = 0; i < n; ++i) {
        uint32_t c = 0, hc = 0;
        if (!mem::Read(arr + 4u * i, &c) || !c || mem::Vtable((void*)(uintptr_t)c) != kWeaponVt) continue;
        if (!mem::Read(c + 0x38, &hc) || !hc) return 0;
        return ((uint64_t)mem::ReadOr<uint32_t>(hc + 0x10, 0) << 32) | mem::ReadOr<uint32_t>(hc + 0xC, 0);
    }
    return 0;
}

// The local player's bone-attached entities whose owner is themselves (the worn weapons): `src` up to kMax.
int ScanWorn(World* world, uint32_t player, uint32_t pskel, uint32_t skip, uint32_t src[kMax]) {
    BigArrayData list;
    if (!mem::Read(&world->m_EntityManager.m_Entities, &list, sizeof(list)) || !list.m_ArrayData || list.m_Size <= 0) return -1;
    const int nobj = list.m_Size > 30000 ? 30000 : list.m_Size;
    int ns = 0;
    for (int i = 0; i < nobj && ns < kMax; ++i) {
        uint32_t hc = 0, e = 0, hier = 0, kind = 0, fh = 0;
        if (!mem::Read((uintptr_t)list.m_ArrayData + 4u * i, &hc) || !hc || !mem::Read(hc, &e) || !e) continue;
        if (e == player || e == skip) continue;
        if (!mem::Read(e + 0x8, &hier) || !hier || !mem::Read(hier + kHierKind, &kind) || kind != 2) continue;
        if (!mem::Read(hier + kHierFather, &fh) || !fh || (uint32_t)(uintptr_t)mem::HandleObject((void*)(uintptr_t)fh) != pskel) continue;
        uint32_t owner = 0;
        if (!mem::Read(hier + kHierOwner, &owner) || owner != e) continue;
        src[ns++] = e;
    }
    return ns;
}

// The bone's data address as sub_758E50 (the callee of 0x0075A3D0, IDA 2026-12-07) computes it, by safe reads: t =
// pose+0xA0; i = u16[[t+0x38] + 2*bone] + 2; j = u16[[t+0x58] + 2*i]; mode = pose+0x90; mode 1: [pose+0xA4] +
// u16[[t+4] + 12*j + 6] (read as 3 int16 by sub_7558E0); else [pose+0xA4] + u16[[t+4] + 2*(mode + 6*j) + 4] (32 bytes).
// Two-machine run 1's second retry (2026-12-07, host crash context 5084_1): the partner's body's pose held a float
// where pose+0xA4 belongs (ecx 0x426EAC30) and sub_7558E0 faulted at 0x007558F9 under this module's call. UNVERIFIED
// why the pose was stale (a freed / rebuilt pose, or another thread replacing it); a pose whose chain does not read is
// skipped for that frame.
std::atomic<uint32_t> g_poseRejects{0};

bool PoseReadable(uint32_t pose, uint8_t bone) {
    uint32_t t = 0, a38 = 0, a58 = 0, a4 = 0, base = 0, mode = 0;
    uint16_t w1 = 0, w2 = 0, w3 = 0;
    if (!mem::Read(pose + 0xA0, &t) || !t || !mem::Read(pose + 0x90, &mode) || !mem::Read(pose + 0xA4, &base) || !base) return false;
    if (!mem::Read(t + 0x38, &a38) || !mem::Read(t + 0x58, &a58) || !mem::Read(t + 4, &a4) || !a38 || !a58 || !a4) return false;
    if (!mem::Read(a38 + 2u * bone, &w1)) return false;
    const uint32_t i = (uint16_t)(w1 + 2);
    if (!mem::Read(a58 + 2u * i, &w2)) return false;
    const uint32_t at = mode == 1 ? a4 + 12u * w2 + 6 : a4 + 2u * (mode + 6u * w2) + 4;
    if (!mem::Read(at, &w3)) return false;
    // mode != 1: sub_758E50 reads the matrix with movaps (0x00758EE2, 0x00758EE9), which faults on an address that is not
    // 16-byte aligned however readable it is. 2026-12-10 S-timer arm 0, host crash context 18684_1: eax 0x3856DE94 at
    // 0x00758EE2, under this module's call, in the ms the host re-cloned the partner's gear after the owner changed outfit
    // and sword in the captain's cabin. A live pose's bone data is aligned (the engine's own reads would fault otherwise).
    if (mode != 1 && ((base + w3) & 0xF)) return false;
    uint8_t probe[32];
    return mem::Read((const void*)(uintptr_t)(base + w3), probe, mode == 1 ? 6 : 32);
}

bool BoneWorld(uint32_t skel, uint8_t bone, HookMath::Transform& out) {
    uint32_t pose = 0; uint8_t f = 0;
    if (!skel || !mem::Read(skel + 0x138, &pose) || !pose || !mem::Read(skel + 0x335, &f)) return false;
    if (!PoseReadable(pose, bone)) {
        if (g_poseRejects.fetch_add(1) < 10) LOGW("[Gear] skeleton %08X pose %08X bone %u: its bone chain does not read; skipped\n", skel, pose, bone);
        return false;
    }
    // bit 0x20: the pose is stale. The engine's own reader (sub_4A1C90) then runs the skeleton's on-demand refresh
    // sub_43ACE0 thiscall(skeleton, char 0, int 0), retn 8: under the skeleton's critical section (+0x104) it rebuilds the
    // pose and clears the bit (play68: without it 90 % of the puppet's ticks found the bit set and skipped the drive).
    if (f & 0x20) {
        Hook::CallClassMethod<void, void*, char, int>(0x0043ACE0, (void*)(uintptr_t)skel, 0, 0);
        // the refresh rebuilds the pose: check the chain again, and read the pose pointer again, before the engine reads it
        if (!mem::Read(skel + 0x138, &pose) || !pose || !PoseReadable(pose, bone)) {
            if (g_poseRejects.fetch_add(1) < 10) LOGW("[Gear] skeleton %08X pose %08X bone %u: unreadable after the refresh; skipped\n", skel, pose, bone);
            return false;
        }
    }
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

// [Coop] PuppetSkinDiag (krys 2026-12-14: on a ledge the partner's body stood still while its swords and pistols moved
// with the player). Read in IDA 2026-12-14: the weapons ride the skeleton's pose root, which the on-demand refresh
// sub_43ACE0 rebuilds from the entity's global matrix; the pose is triple-buffered (skeleton +0x13C/+0x140/+0x144, current
// at +0x138) and sub_42B970 swaps it once per frame (frame stamp at +0x2C4) and only then hands the new pose to the
// renderer (a per-frame record of sub_423260: +100 = pose, +116 |= 4). So a body drawn still while the weapons move would
// be a pose that is no longer swapped / handed over. Read-only snapshot, taken before our own refresh.
bool SkinProbe(void* ent, SkinSnap& out) {
    const uint32_t skel = SkeletonOf((uint32_t)(uintptr_t)ent);
    if (!skel || !mem::Read(skel + 0x335, &out.flags) || !mem::Read(skel + 0x2C4, &out.stamp) || !mem::Read(skel + 0x138, &out.pose)) return false;
    float r[4] = {};
    if (!out.pose || !mem::Read((const void*)(uintptr_t)out.pose, r, sizeof(r))) return false;
    out.root[0] = r[0]; out.root[1] = r[1]; out.root[2] = r[2];
    // The skeleton's own world root (+0xD0 position, +0xE0 rotation): its update (vtable 0x01E41E58 slot 44, sub_453740)
    // runs sub_431E90(0), which swaps the pose (sub_42B970) and then copies the entity's global matrix (sub_42AC30) into
    // +0xD0/+0xE0. With a3 != 0 the root is NOT taken from the entity (IDA 2026-12-15). A root that stays put while the
    // entity moves is the stuck body; a stamp that stops is the update not running at all.
    float sr[4] = {};
    if (mem::Read((const void*)(uintptr_t)(skel + 0xD0), sr, sizeof(sr))) { out.skelRoot[0] = sr[0]; out.skelRoot[1] = sr[1]; out.skelRoot[2] = sr[2]; }
    HookMath::Transform em;
    if (!mem::Read(&((Entity*)ent)->m_GlobalMatrix, &em, sizeof(em))) return false;
    out.ent[0] = em.M41; out.ent[1] = em.M42; out.ent[2] = em.M43;
    return true;
}

bool BoneOf(void* ent, uint8_t bone, HookMath::Transform& out) {
    return BoneWorld(SkeletonOf((uint32_t)(uintptr_t)ent), bone, out);
}

uint32_t VisualOf(uint32_t ent) {
    uint32_t arr = 0; uint16_t n = 0;
    if (!ent || !mem::Read(ent + 0x60, &arr) || !arr || !mem::Read(ent + 0x66, &n) || n > 96) return 0;
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t c = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
        if (c && mem::ReadOr<uint32_t>(c, 0) == 0x01E7F568u) return c;
    }
    return 0;
}

uint64_t VisualMeshId(uint32_t ent) {
    const uint32_t v = VisualOf(ent), hc = v ? mem::ReadOr<uint32_t>(v + 0xC, 0) : 0;
    if (!hc) return 0;
    return ((uint64_t)mem::ReadOr<uint32_t>(hc + 0x10, 0) << 32) | mem::ReadOr<uint32_t>(hc + 0xC, 0);
}

// The game's Visual::SetMesh 0x0087D470 (thiscall Visual*, Handle* container; retn 4 at 0x0087D523), as sub_538440 calls
// it through sub_87E4D0: the old render object (+0x10) is unregistered (sub_871C90) and destroyed (sub_A1E800), the new
// container counted up and the old one down, and +0x10 rebuilt from the new mesh (sub_876920). Our earlier hand set changed
// +0xC only: +0x10 kept drawing the old mesh (2026-12-12: the drawn sword did not change) while our count-down left that
// mesh to the game's free (krys live 2026-12-13 guest crash 008AF868, dump 14292: a freed draw item of the hand-set clone).
// Game tick only.
void SetMesh(uint32_t vis, uint32_t container) {
    uint32_t c = container;
    CrashCtx::Crumb("gear setmesh", vis, container);
    Hook::CallClassMethod<int, void*, uint32_t*>(0x0087D470, (void*)(uintptr_t)vis, &c);
}

int Attach(void* puppet, Set& s, const uint8_t* wtypes, const uint64_t* meshes, int nMeshes, void* const* templates) {
    World* world = World::GetCurrentWorld();
    Entity* player = world ? world->GetPlayer() : nullptr;
    const uint32_t pskel = player ? SkeletonOf((uint32_t)(uintptr_t)player) : 0;
    if (!pskel || !SkeletonOf((uint32_t)(uintptr_t)puppet)) return -1;
    uint32_t src[kMax] = {};
    const int ns = ScanWorn(world, (uint32_t)(uintptr_t)player, pskel, (uint32_t)(uintptr_t)puppet, src);
    if (ns < 0) return -1;
    for (int k = 0; k < ns; ++k) {
        const uint32_t e = src[k];
        uint32_t hier = 0; uint8_t bone = 0; HookMath::Transform local, global, bw;
        if (!mem::Read(e + 0x8, &hier) || !mem::Read(hier + kHierBone, &bone) || !mem::Read(hier + kHierLocal, &local) ||
            !mem::Read(e + 0x10, &global))
            continue;
        // self-check (the oracle for the math): local x bone must land on the weapon's own global matrix
        float err = -1.0f, alt = -1.0f;
        if (BoneWorld(pskel, bone, bw)) { err = Dist(HookMath::Multiply(local, bw), global); alt = Dist(HookMath::Multiply(bw, local), global); }
        // [Coop] PuppetWeaponTemplates: the partner's own weapon of this type, from the game's item table (engine/itemtable),
        // when its template entity is loaded here; it keeps our source's bone and local (the same holster for the type).
        const int wt0 = WeaponTypeOf(e);
        void* tpl = nullptr;
        if (templates && wt0 >= 0)
            for (int m = 0; m < nMeshes; ++m) if (wtypes[m] == (uint8_t)wt0 && templates[m]) tpl = templates[m];
        // 4417f89 S-sea-ai (both copies): sub_527BA0 on an item-table template (vt 0x02710484) gives an object with no +8
        // hierarchy component (a template never added to a world), so the clone is always made from our worn source, and
        // the template's loaded mesh replaces the clone's (below); a template without one leaves our clone as it is.
        CrashCtx::Crumb("gear clone", e, bone);
        void* out = nullptr;
        Hook::CallClassMethod<int, void*, void**>(0x00527BA0, (void*)(uintptr_t)e, &out);
        uint32_t ch = 0;
        if (!out || !mem::Read((uintptr_t)out + 0x8, &ch) || !ch) {
            LOGW("[Gear] source %08X (bone %u): the instantiate gave no entity\n", e, bone);
            continue;
        }
        *(uint32_t*)(uintptr_t)(ch + kHierKind) = 0;   // the clone's father kind: none (no engine pull/push to the player)
        const int wt = WeaponTypeOf(e);
        bool tplMesh = false;
        if (tpl && !Cfg().puppetWeaponMeshSwap) {
            LOGI("[Gear] clone of type %d: the partner's template %p found; its mesh is not set (PuppetWeaponMeshSwap=0)\n", wt, tpl);
        } else if (tpl) {   // the partner's template's visual mesh, a container the template holds loaded
            const uint32_t tv = VisualOf((uint32_t)(uintptr_t)tpl), vis = VisualOf((uint32_t)(uintptr_t)out);
            const uint32_t nh = tv ? mem::ReadOr<uint32_t>(tv + 0xC, 0) : 0;
            const bool loaded = nh && (mem::ReadOr<uint32_t>(nh + 8, 0) & 0x80000000u) && mem::ReadOr<uint32_t>(nh, 0);
            const uint64_t want = VisualMeshId((uint32_t)(uintptr_t)tpl), have = VisualMeshId(e);
            if (loaded && vis && want != have) {
                SetMesh(vis, nh);
                ++s.tplSet; tplMesh = true;
                LOGI("[Gear] clone of type %d: the partner's template %p mesh %016llX set (ours %016llX)\n", wt, tpl, (unsigned long long)want,
                     (unsigned long long)have);
            } else {
                LOGI("[Gear] clone of type %d: the partner's template %p mesh %016llX %s (ours %016llX kept)\n", wt, tpl, (unsigned long long)want,
                     !tv ? "none (no visual)" : !loaded ? "not loaded" : !vis ? "unset (our clone has no visual)" : "is ours", (unsigned long long)have);
            }
        }
        if (!tplMesh && meshes && wt >= 0) {   // [Coop] PuppetWeapons: the partner's mesh for this weapon type
            uint64_t want = 0;
            for (int m = 0; m < nMeshes; ++m) if (wtypes[m] == (uint8_t)wt) want = meshes[m];
            const uint64_t have = VisualMeshId(e);
            const uint32_t vis = VisualOf((uint32_t)(uintptr_t)out);
            if (want && want != have && vis) {
                bool asked = false;
                void* const* f = engine::puppet::HeldResource(want, 0x02595BC8u, true, &asked);
                if (f) {
                    // Run s18 (guest dump AC4BFSP.exe.25688.dmp): the engine's handle copy sub_A2D870 faulted in its
                    // duplication-scope record (sub_A2AA00, write 0x72). The assignment by hand: the container's count
                    // (+8, low 24 bits, as sub_A2D870 / sub_8768E0 count it) up for ours; the old one's down, never to
                    // zero by us (a container at 0 would need sub_A0C160, which we do not call: at worst it leaks).
                    SetMesh(vis, (uint32_t)(uintptr_t)*f);
                    ++s.meshSet;
                    LOGI("[Gear] clone of type %d: partner mesh %016llX set (ours %016llX)\n", wt, (unsigned long long)want, (unsigned long long)have);
                } else {
                    ++s.meshPending;
                    LOGI("[Gear] clone of type %d: partner mesh %016llX not loaded here%s (ours %016llX kept)\n", wt, (unsigned long long)want,
                         asked ? ", load asked" : "", (unsigned long long)have);
                }
            }
        }
        world->AddEntity((Entity*)out);                   // deferred by the engine to the next frame
        ship::Track(out);   // [Coop] RemoveOnce: a travel's World sweep removes runtime-built clones too (entity-lifecycle.md)
        s.clone[s.n] = out; s.bone[s.n] = bone; s.local[s.n] = local; s.wtype[s.n] = (uint8_t)(wt < 0 ? 0xFF : wt);
        s.hidden[s.n] = (uint8_t)((mem::ReadOr<uint32_t>(e + 0x50, 0) >> 7) & 1); s.unposed[s.n] = 0; ++s.n;
        LOGI("[Gear] source %08X bone %u -> clone %p (weapon type %d); self-check local x bone %.3f m (bone x local %.3f m)\n", e, bone, out, wt, err, alt);
    }
    // [Coop] PuppetWeaponTemplates: a partner weapon type we do not wear (a rope dart, a blowpipe the partner has unlocked):
    // its template is instantiated too, but has no bone or local of ours; it stays unposed (not driven, so it sits where the
    // instantiate left it, hidden) until the partner's worn stream (PuppetGear=2, Apply) gives its bone and local.
    for (int m = 0; templates && m < nMeshes && s.n < kMax; ++m) {
        if (!templates[m]) continue;
        bool have = false;
        for (int k = 0; k < s.n; ++k) have = have || s.wtype[k] == wtypes[m];
        if (have) continue;
        // 4417f89: a template's instantiate has no +8 hierarchy (the type-7 template gave 'no entity' on both copies), and
        // the object it returned was left unfreed; not instantiated any more (a partner-only type needs another source)
        LOGI("[Gear] partner-only weapon type %u (template %p): not instantiated (a template clone has no hierarchy)\n", wtypes[m], templates[m]);
        continue;
        CrashCtx::Crumb("gear template only", (uint32_t)(uintptr_t)templates[m], wtypes[m]);
        void* out = nullptr;
        Hook::CallClassMethod<int, void*, void**>(0x00527BA0, templates[m], &out);
        uint32_t ch = 0;
        if (!out || !mem::Read((uintptr_t)out + 0x8, &ch) || !ch) { LOGW("[Gear] template %p (type %u): no entity\n", templates[m], wtypes[m]); continue; }
        *(uint32_t*)(uintptr_t)(ch + kHierKind) = 0;
        ((Entity*)out)->SetIsHidden(1);
        world->AddEntity((Entity*)out);
        ship::Track(out);
        s.clone[s.n] = out; s.bone[s.n] = 0; s.local[s.n] = HookMath::Transform{}; s.wtype[s.n] = wtypes[m];
        s.hidden[s.n] = 1; s.unposed[s.n] = 1; ++s.n; ++s.tplSet;
        LOGI("[Gear] partner-only weapon type %u: clone %p from template %p (hidden until the partner's worn stream poses it)\n",
             wtypes[m], out, templates[m]);
    }
    return s.n;
}

int Drive(void* puppet, const Set& s) {
    const uint32_t skel = SkeletonOf((uint32_t)(uintptr_t)puppet);
    int w = 0;
    for (int k = 0; k < s.n; ++k) {
        if (!s.clone[k] || ship::RemoveRequested(s.clone[k])) continue;   // RemoveOnce: removal queued, no more writes
        if (s.unposed[k]) continue;   // PuppetWeaponTemplates: no bone yet
        HookMath::Transform bw;
        if (!BoneWorld(skel, s.bone[k], bw)) continue;
        HookMath::Transform g = HookMath::Multiply(s.local[k], bw);
        if (!finite::WriteOk("gear::Drive", s.clone[k], g)) continue;
        ((Entity*)s.clone[k])->SetGlobalMatrixInternal(&g, false);
        ++w;
    }
    return w;
}

namespace {
uint32_t g_src[kMax] = {}; int g_srcN = 0; uint32_t g_srcPlayer = 0; uint64_t g_srcScanTick = 0, g_tick = 0;
}

// [Log] GearSig (krys 2026-12-13: relay the partner's sword / pistol): what tells one sword from another on a worn weapon
// entity. Logged once per new source: its component vtables, and under its Visual (vt 0x01E7F568) every handle container
// reached within two hops (object vtable + object id), so two runs with different swords show which ids change.
// Read-only; the class names (Visual, LODSelector 0x01E7ECC0, MeshInstanceData 0x02596100, Mesh 0x02595BC8) are the class
// map's; which field holds the mesh is NOT known: this is the probe for it.
uint32_t g_sigDone[32] = {}; int g_sigN = 0;
bool InExe(uint32_t v) { return v >= 0x00401000u && v < 0x0527E000u; }
void SigHandles(const char* what, uint32_t obj, int depth, char* out, size_t cap, size_t& o) {
    uint32_t d[0x30] = {};
    if (!mem::Read((const void*)(uintptr_t)obj, d, sizeof(d))) return;
    for (int i = 1; i < 0x30 && o + 64 < cap; ++i) {
        const uint32_t p = d[i];
        if (!p || (p & 3) || p < 0x10000) continue;
        uint32_t h[5] = {};
        if (!mem::Read((const void*)(uintptr_t)p, h, sizeof(h))) continue;
        // a handle container: +0 object (or 0), +0xC/+0x10 a 64-bit id with a non-zero high or low part, +8 flags
        if ((h[3] || h[4]) && (!h[0] || InExe(mem::ReadOr<uint32_t>(h[0], 0))) && h[3] != p) {
            const uint32_t ovt = h[0] ? mem::ReadOr<uint32_t>(h[0], 0) : 0;
            if (h[0] && !InExe(ovt)) continue;
            o += (size_t)snprintf(out + o, cap - o, " %s+%X:hc{id %08X%08X vt %08X}", what, i * 4, h[4], h[3], ovt);
            continue;
        }
        const uint32_t vt = h[0];
        if (depth > 0 && (vt == 0x01E7ECC0u || vt == 0x02596100u || vt == 0x02595BC8u)) {
            o += (size_t)snprintf(out + o, cap - o, " %s+%X:obj{vt %08X}", what, i * 4, vt);
            char sub[16]; snprintf(sub, sizeof(sub), "%s.%X", what, i * 4);
            SigHandles(sub, p, depth - 1, out, cap, o);
        }
    }
}
void LogSig(uint32_t e) {
    if (!Cfg().logGearSig) return;
    for (int i = 0; i < g_sigN; ++i) if (g_sigDone[i] == e) return;
    if (g_sigN < 32) g_sigDone[g_sigN++] = e;
    uint32_t arr = 0; uint16_t n = 0;
    if (!mem::Read(e + 0x60, &arr) || !arr || !mem::Read(e + 0x66, &n) || n > 96) return;
    char b[1600]; size_t o = 0; b[0] = 0;
    const uint32_t own = mem::ReadOr<uint32_t>(e + 0xC8, 0);
    o += (size_t)snprintf(b + o, sizeof(b) - o, "type %d self id %08X%08X comps", WeaponTypeOf(e), own ? mem::ReadOr<uint32_t>(own + 0x10, 0) : 0,
                          own ? mem::ReadOr<uint32_t>(own + 0xC, 0) : 0);
    uint32_t visual = 0;
    for (uint16_t i = 0; i < n && o + 16 < sizeof(b); ++i) {
        const uint32_t c = mem::ReadOr<uint32_t>(arr + 4u * i, 0), vt = c ? mem::ReadOr<uint32_t>(c, 0) : 0;
        o += (size_t)snprintf(b + o, sizeof(b) - o, " %08X", vt);
        if (vt == 0x01E7F568u) visual = c;
    }
    LOGI("[GearSig] %08X %s\n", e, b);
    if (visual) { o = 0; b[0] = 0; SigHandles("V", visual, 2, b, sizeof(b), o); LOGI("[GearSig] %08X visual%s\n", e, b); }
}

int ReadWorn(Worn out[kMax]) {
    ++g_tick;
    World* world = World::GetCurrentWorld();
    Entity* player = world ? world->GetPlayer() : nullptr;
    const uint32_t pl = (uint32_t)(uintptr_t)player, pskel = pl ? SkeletonOf(pl) : 0;
    if (!pskel) { g_srcN = 0; return 0; }
    // a cached source is valid while it is still its own owner and keeps a WeaponComponent (its father may change on a draw)
    bool ok = pl == g_srcPlayer && g_srcN > 0 && g_tick - g_srcScanTick < 150;   // ~5 s at 30 Hz
    for (int k = 0; ok && k < g_srcN; ++k) {
        uint32_t hier = 0, owner = 0;
        ok = mem::Read(g_src[k] + 0x8, &hier) && hier && mem::Read(hier + kHierOwner, &owner) && owner == g_src[k] &&
             WeaponTypeOf(g_src[k]) >= 0;
    }
    if (!ok) {
        // keep the known set when a rescan finds fewer (a drawn weapon may leave kind 2 on our skeleton): union by entity
        uint32_t found[kMax] = {}; const int nf = ScanWorn(world, pl, pskel, 0, found);
        if (nf < 0) return 0;
        uint32_t keep[kMax] = {}; int nk = 0;
        if (pl == g_srcPlayer)
            for (int k = 0; k < g_srcN; ++k) {
                uint32_t hier = 0, owner = 0;
                if (mem::Read(g_src[k] + 0x8, &hier) && hier && mem::Read(hier + kHierOwner, &owner) && owner == g_src[k] &&
                    WeaponTypeOf(g_src[k]) >= 0)
                    keep[nk++] = g_src[k];
            }
        for (int i = 0; i < nf && nk < kMax; ++i) {
            bool dup = false;
            for (int k = 0; k < nk; ++k) dup = dup || keep[k] == found[i];
            if (!dup) keep[nk++] = found[i];
        }
        memcpy(g_src, keep, sizeof(g_src)); g_srcN = nk; g_srcPlayer = pl; g_srcScanTick = g_tick;
    }
    int n = 0;
    for (int k = 0; k < g_srcN; ++k) {
        const uint32_t e = g_src[k];
        uint32_t hier = 0, kind = 0;
        Worn& w = out[n];
        if (!mem::Read(e + 0x8, &hier) || !hier || !mem::Read(hier + kHierKind, &kind) || !mem::Read(hier + kHierBone, &w.bone) ||
            !mem::Read(hier + kHierLocal, &w.local))
            continue;
        const int wt = WeaponTypeOf(e);
        if (wt < 0) continue;
        w.type = (uint8_t)wt; w.kind = (uint8_t)(kind > 255 ? 255 : kind);
        w.mesh = VisualMeshId(e);
        w.item = ItemIdOfEnt(e);
        LogSig(e);
        w.hidden = (uint8_t)((mem::ReadOr<uint32_t>(e + 0x50, 0) >> 7) & 1);
        ++n;
    }
    return n;
}

void* WornWeaponOf(void* body, int* typeOut) {
    World* world = World::GetCurrentWorld();
    const uint32_t b = (uint32_t)(uintptr_t)body, skel = b ? SkeletonOf(b) : 0;
    if (!world || !skel) return nullptr;
    uint32_t src[kMax] = {};
    const int n = ScanWorn(world, b, skel, 0, src);
    for (int k = 0; k < n; ++k) {
        const int t = WeaponTypeOf(src[k]);
        if (t >= 0) { if (typeOut) *typeOut = t; return (void*)(uintptr_t)src[k]; }
    }
    return nullptr;
}

void* LocalWeaponOfType(int type) {
    if (type < 0) return nullptr;
    Worn tmp[kMax];
    ReadWorn(tmp);
    for (int k = 0; k < g_srcN; ++k)
        if (WeaponTypeOf(g_src[k]) == type) return (void*)(uintptr_t)g_src[k];
    return nullptr;
}

int Apply(Set& s, const Worn* w, int n) {
    int matched = 0;
    for (int i = 0; i < n; ++i)
        for (int k = 0; k < s.n; ++k) {
            if (!s.clone[k] || s.wtype[k] != w[i].type) continue;
            ++matched;
            if (w[i].kind == 2) { s.bone[k] = w[i].bone; s.local[k] = w[i].local; s.unposed[k] = 0; }
            if (w[i].hidden != s.hidden[k] && !s.unposed[k]) {   // an unposed template clone stays hidden
                CrashCtx::Crumb("gear hide", (uint32_t)(uintptr_t)s.clone[k], w[i].hidden);
                ((Entity*)s.clone[k])->SetIsHidden(w[i].hidden ? 1 : 0);
                s.hidden[k] = w[i].hidden;
            }
            break;
        }
    return matched;
}

void Release(Set& s, bool engineFreed) {
    World* world = engineFreed ? nullptr : World::GetCurrentWorld();
    for (int k = 0; k < s.n; ++k) {
        if (s.clone[k] && world && !ship::RemoveRequested(s.clone[k])) world->RemoveEntity((Entity*)s.clone[k]);   // RemoveOnce: not twice
        ship::Untrack(s.clone[k]);
        s.clone[k] = nullptr;
    }
    s.n = 0; s.meshSet = 0; s.meshPending = 0; s.tplSet = 0;
}

int WeaponTypeOfEntity(void* ent) { return WeaponTypeOf((uint32_t)(uintptr_t)ent); }

}  // namespace v2::engine::gear

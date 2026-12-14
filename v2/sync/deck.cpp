// sync/deck (deck.h).
#include "deck.h"
#include "peership.h"
#include "ships.h"
#include "../sdk/naval.h"
#include "../sdk/entity.h"
#include "../core/tick.h"
#include "../net/net.h"
#include "../core/config.h"
#include "../core/mem.h"

#include <atomic>
#include <cmath>

namespace v2::deck {
namespace {

struct Frame { float R[3][3]; float t[3]; };

bool FrameOf(void* ent, Frame& f) {
    HookMath::Transform m;
    if (!ent || !sdk::naval::ship::EntityMatrix(ent, &m)) return false;
    f.R[0][0] = m.M11; f.R[0][1] = m.M12; f.R[0][2] = m.M13;
    f.R[1][0] = m.M21; f.R[1][1] = m.M22; f.R[1][2] = m.M23;
    f.R[2][0] = m.M31; f.R[2][1] = m.M32; f.R[2][2] = m.M33;
    f.t[0] = m.M41; f.t[1] = m.M42; f.t[2] = m.M43;
    return std::isfinite(f.t[0]) && std::isfinite(f.t[1]) && std::isfinite(f.t[2]);
}

void Rot(const float q[4], float B[3][3]) {
    HookMath::Quaternion hq; hq.x = q[0]; hq.y = q[1]; hq.z = q[2]; hq.w = q[3];
    HookMath::Transform m; HookMath::ToMatrix(&hq, &m);
    B[0][0] = m.M11; B[0][1] = m.M12; B[0][2] = m.M13;
    B[1][0] = m.M21; B[1][1] = m.M22; B[1][2] = m.M23;
    B[2][0] = m.M31; B[2][1] = m.M32; B[2][2] = m.M33;
}

void Quat(const float B[3][3], float q[4]) {
    HookMath::Transform m{};
    m.M11 = B[0][0]; m.M12 = B[0][1]; m.M13 = B[0][2];
    m.M21 = B[1][0]; m.M22 = B[1][1]; m.M23 = B[1][2];
    m.M31 = B[2][0]; m.M32 = B[2][1]; m.M33 = B[2][2]; m.M44 = 1.0f;
    HookMath::Quaternion hq; HookMath::FromMatrix(&m, &hq);
    q[0] = hq.x; q[1] = hq.y; q[2] = hq.z; q[3] = hq.w;
}

// world = local x R + t  =>  local = (world - t) x R^T; rotations: B = L x R  =>  L = B x R^T
void PointToLocal(const Frame& f, const float p[3], float l[3]) {
    const float d[3] = { p[0] - f.t[0], p[1] - f.t[1], p[2] - f.t[2] };
    for (int j = 0; j < 3; ++j) l[j] = d[0] * f.R[j][0] + d[1] * f.R[j][1] + d[2] * f.R[j][2];
}

bool RefOf(void* hull, Ref& ref) {
    if (!hull) return false;
    if (hull == sdk::naval::ship::PlayerShip()) { ref.kind = kJackdaw; ref.id = net::SelfId(); return ref.id < net::kMaxPeers; }
    for (uint8_t p = 0; p < net::kMaxPeers; ++p)
        if (p != net::SelfId() && peership::GhostEntity(p) == hull) { ref.kind = kJackdaw; ref.id = p; return true; }
    if (const uint32_t id = ships::NetIdOfHull(hull)) { ref.kind = kAiShip; ref.id = id; return true; }
    return false;
}

// [Coop] CrewDeckDrawn: a partner's ghost is a deck only while it is in the world. ent+0xD0 is World::AddEntity's count
// (sub_5A7F20 lock xadd +1 at 0x005A7F39; sub_5A8080 lock xadd -1 at 0x005A8097, IDA 2026-12-13); live s7 (guest 21332)
// read 0 on a held ghost that was not drawn. A removal queued since we built it (RemoveOnce watch) counts as gone too.
// Our own Jackdaw and AI hulls are not gated: their +0xD0 was not measured.
std::atomic<uint32_t> g_undrawn{0};
bool Drawn(void* hull, const Ref& ref) {
    if (!Cfg().crewDeckDrawn || !hull) return hull != nullptr;
    if (sdk::naval::ship::RemoveRequested(hull)) { g_undrawn.fetch_add(1, std::memory_order_relaxed); return false; }
    if (ref.kind == kJackdaw && ref.id != net::SelfId() && sdk::naval::ship::WorldAdds(hull) <= 0) { g_undrawn.fetch_add(1, std::memory_order_relaxed); return false; }
    return true;
}

// The candidate ships of this tick, read once (an owner streams up to ~40 bodies a scan).
struct Cand { void* ent; Frame f; float hx, hy; Ref ref; };
Cand     g_c[100];
int      g_cn = 0;
uint64_t g_cTick = ~0ull;
void Candidates() {
    const uint64_t t = tick::TickCount();
    if (t == g_cTick) return;
    g_cTick = t; g_cn = 0;
    void* cand[100]; int n = 0;
    if (void* mine = sdk::naval::ship::PlayerShip()) cand[n++] = mine;
    for (uint8_t p = 0; p < net::kMaxPeers && n < 100; ++p)
        if (p != net::SelfId()) if (void* g = peership::GhostEntity(p)) cand[n++] = g;
    sdk::naval::ship::Hull h[96];
    const int k = sdk::naval::ship::List(h, 96);
    for (int i = 0; i < k && n < 100; ++i) {
        bool dup = false;
        for (int j = 0; j < n; ++j) if (cand[j] == h[i].ent) { dup = true; break; }
        if (!dup) cand[n++] = h[i].ent;
    }
    for (int i = 0; i < n; ++i) {
        Cand c{}; c.ent = cand[i];
        if (!c.ent || !FrameOf(c.ent, c.f) || !sdk::naval::ship::HalfExtent(c.ent, &c.hx, &c.hy) || !RefOf(c.ent, c.ref)) continue;
        if (!Drawn(c.ent, c.ref)) continue;   // [Coop] CrewDeckDrawn
        g_c[g_cn++] = c;
    }
}

// [Coop] CrewDeckDrawn: the ship the engine says this body stands on. Human::SetOnShip sub_16B04F0 (IDA 2026-12-13) writes
// Human+0xB2C = 0x0101 (m_IsOnShip at +0xB2D) and Human+0xB30 = the ship's own handle record (ship+0xC8, the record's +0 is
// the object); its caller is the HumanGround ground step sub_1D45570 (docs/v2/re/ship-crew.md F1). Null: none / unreadable.
// UNVERIFIED: that +0xB30 is cleared when a body leaves a ship (only used when that ship's box also holds the body).
void* EngineShipOf(void* body) {
    if (!body) return nullptr;
    void* h = sdk::entity::HumanOf(body);
    if (!h) return nullptr;
    if (!mem::ReadOr<uint8_t>((uintptr_t)h + 0xB2D, 0)) return nullptr;
    const uint32_t rec = mem::ReadOr<uint32_t>((uintptr_t)h + 0xB30, 0);
    if (!rec || rec == 0x04DD5F8Cu) return nullptr;   // the empty container (engine/ship.cpp Resolve)
    const uint32_t o = mem::ReadOr<uint32_t>(rec, 0);
    return (o && o != 0x04DD5F8Cu) ? (void*)(uintptr_t)o : nullptr;
}
std::atomic<uint32_t> g_engPick{0}, g_engOverride{0};

bool FindImpl(void* body, const float pos[3], const float quat[4], Ref& ref, float lpos[3], float lquat[4]) {
    Candidates();
    void* const eng = (Cfg().crewDeckDrawn && body) ? EngineShipOf(body) : nullptr;
    const Cand* best = nullptr; float bestD = 1e30f; float bl[3] = {};
    const Cand* engC = nullptr; float el[3] = {};
    for (int i = 0; i < g_cn; ++i) {
        const Cand& c = g_c[i]; float l[3];
        PointToLocal(c.f, pos, l);
        if (!(fabsf(l[0]) <= c.hx + 1.0f && fabsf(l[1]) <= c.hy + 1.0f && l[2] >= -3.0f && l[2] <= 40.0f)) continue;
        if (eng && c.ent == eng) { engC = &c; el[0] = l[0]; el[1] = l[1]; el[2] = l[2]; }
        const float d = l[0] * l[0] + l[1] * l[1];
        if (d < bestD) { bestD = d; best = &c; bl[0] = l[0]; bl[1] = l[1]; bl[2] = l[2]; }
    }
    if (engC) {   // the engine's own answer wins over the nearest box (two hulls overlapping)
        g_engPick.fetch_add(1, std::memory_order_relaxed);
        if (engC != best) g_engOverride.fetch_add(1, std::memory_order_relaxed);
        best = engC; bl[0] = el[0]; bl[1] = el[1]; bl[2] = el[2];
    }
    if (!best) return false;
    ref = best->ref;
    float B[3][3], L[3][3];
    Rot(quat, B);
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) L[i][j] = B[i][0] * best->f.R[j][0] + B[i][1] * best->f.R[j][1] + B[i][2] * best->f.R[j][2];
    Quat(L, lquat);
    lpos[0] = bl[0]; lpos[1] = bl[1]; lpos[2] = bl[2];
    return true;
}

}  // namespace

bool Find(const float pos[3], const float quat[4], Ref& ref, float lpos[3], float lquat[4]) {
    return FindImpl(nullptr, pos, quat, ref, lpos, lquat);
}
bool FindFor(void* body, const float pos[3], const float quat[4], Ref& ref, float lpos[3], float lquat[4]) {
    return FindImpl(body, pos, quat, ref, lpos, lquat);
}

void* Resolve(const Ref& ref) {
    void* hull = nullptr;
    if (ref.kind == kJackdaw) {
        if (ref.id >= net::kMaxPeers) return nullptr;
        hull = ref.id == net::SelfId() ? sdk::naval::ship::PlayerShip() : peership::GhostEntity((uint8_t)ref.id);
    } else if (ref.kind == kAiShip) hull = ships::HullOfNetId(ref.id);
    return Drawn(hull, ref) ? hull : nullptr;   // [Coop] CrewDeckDrawn: an undrawn ghost is no hull (its crew is hidden)
}

DrawnStats Stats() {
    DrawnStats d;
    d.undrawn = g_undrawn.load(std::memory_order_relaxed);
    d.engPick = g_engPick.load(std::memory_order_relaxed);
    d.engOverride = g_engOverride.load(std::memory_order_relaxed);
    return d;
}

bool ToWorld(void* hull, const float lpos[3], const float lquat[4], HookMath::Transform& out) {
    Frame f;
    if (!FrameOf(hull, f)) return false;
    float L[3][3], B[3][3];
    Rot(lquat, L);
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) B[i][j] = L[i][0] * f.R[0][j] + L[i][1] * f.R[1][j] + L[i][2] * f.R[2][j];
    out = HookMath::Transform{};
    out.M11 = B[0][0]; out.M12 = B[0][1]; out.M13 = B[0][2];
    out.M21 = B[1][0]; out.M22 = B[1][1]; out.M23 = B[1][2];
    out.M31 = B[2][0]; out.M32 = B[2][1]; out.M33 = B[2][2];
    for (int k = 0; k < 3; ++k) (&out.M41)[k] = f.t[k] + lpos[0] * f.R[0][k] + lpos[1] * f.R[1][k] + lpos[2] * f.R[2][k];
    out.M44 = 1.0f;
    return true;
}

}  // namespace v2::deck

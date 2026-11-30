// sync/peership (peership.h).
#include "peership.h"
#include "avatar.h"
#include "kinds.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/interp.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../engine/avatar.h"
#include "../engine/ship.h"
#include "../engine/spawnlib.h"
#include "../net/net.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace v2::peership {
namespace {

constexpr uint64_t kStreamUs = 50000, kStatsUs = 5000000, kTrackUs = 500000, kGoneUs = 5000000;
constexpr uint64_t kAskGapUs = 5000000, kAskTimeoutUs = 30000000, kFightGapUs = 1000000;
constexpr int64_t  kExtrapUs = 150000;
constexpr uint8_t  kRecLenV1 = 12 + 16;              // pos + quat (4b drive, S-sea-ghost run 1)
constexpr uint8_t  kRecLen = kRecLenV1 + 1 + 12 + 16;  // + flags + the sender's deck pose (4b-2)
// flags: bit 0 aboard its own ship; bit 1 sail known, bits 2-3 SailState; bit 4 captain known, bit 5 CaptainAtWheel
constexpr uint8_t  kAboard = 1, kSailKnown = 2, kCaptKnown = 16, kCaptAt = 32;
constexpr int      kBins = 41;                         // 0.05 m bins, the last one is >= 2 m
constexpr float    kBinM = 0.05f;

// The same as sync/ships: host time at this tick's start, and the A1 metric (frames over 15 m/s^2 of second difference).
uint64_t HostAtTick(uint64_t nowUs) { return net::HostNowUs() - (clock::NowUs() - nowUs); }
struct Jit { float p0[3] = {}, p1[3] = {}; uint64_t t0 = 0, t1 = 0; int hist = 0; };
bool JitStep(Jit& j, const float a[3], uint64_t tUs, bool* over, float* step2) {
    bool have = false;
    if (j.hist >= 2 && tUs > j.t1 && j.t1 > j.t0) {
        const float dt1 = (float)(tUs - j.t1) / 1e6f, dt0 = (float)(j.t1 - j.t0) / 1e6f;
        float acc2 = 0;
        for (int k = 0; k < 3; ++k) { const float v1 = (a[k] - j.p1[k]) / dt1, v0 = (j.p1[k] - j.p0[k]) / dt0; const float ak = (v1 - v0) / ((dt1 + dt0) * 0.5f); acc2 += ak * ak; }
        *over = acc2 > 225.0f;
        *step2 = (a[0] - j.p1[0]) * (a[0] - j.p1[0]) + (a[1] - j.p1[1]) * (a[1] - j.p1[1]) + (a[2] - j.p1[2]) * (a[2] - j.p1[2]);
        have = true;
    }
    memcpy(j.p0, j.p1, sizeof(j.p0)); j.t0 = j.t1; memcpy(j.p1, a, sizeof(j.p1)); j.t1 = tUs; if (j.hist < 2) ++j.hist;
    return have;
}

// ---- frames (row vectors: world = local x R + t, R = ToMatrix(quat), the conversion the ghost drive uses; v1 GhLocalOf)
void RotRows(const float q[4], float R[3][3]) {
    HookMath::Quaternion qq; qq.x = q[0]; qq.y = q[1]; qq.z = q[2]; qq.w = q[3];
    HookMath::Transform m; HookMath::ToMatrix(&qq, &m);
    R[0][0] = m.M11; R[0][1] = m.M12; R[0][2] = m.M13;
    R[1][0] = m.M21; R[1][1] = m.M22; R[1][2] = m.M23;
    R[2][0] = m.M31; R[2][1] = m.M32; R[2][2] = m.M33;
}
void Rows(const HookMath::Transform& m, float R[3][3]) {
    R[0][0] = m.M11; R[0][1] = m.M12; R[0][2] = m.M13;
    R[1][0] = m.M21; R[1][1] = m.M22; R[1][2] = m.M23;
    R[2][0] = m.M31; R[2][1] = m.M32; R[2][2] = m.M33;
}
// local position of world point p in the frame (R, t)
void ToLocal(const float R[3][3], const float t[3], const float p[3], float lp[3]) {
    const float d[3] = { p[0] - t[0], p[1] - t[1], p[2] - t[2] };
    for (int j = 0; j < 3; ++j) lp[j] = d[0] * R[j][0] + d[1] * R[j][1] + d[2] * R[j][2];
}
bool ReadMatrix(void* ent, HookMath::Transform& m) { return engine::ship::EntityMatrix(ent, &m); }

// ---- local water (v1 ShipLocalWater, phase1.cpp:9595-9710: plane from five samples, EMA draft, normal tilt) ----------
// Level frame of a transform: e1 = its y row flattened, e0 = e1 x Z (v1 LwLevelFrame).
bool LevelFrame(const HookMath::Transform& m, float e0[2], float e1[2]) {
    e1[0] = m.M21; e1[1] = m.M22;
    const float l = sqrtf(e1[0] * e1[0] + e1[1] * e1[1]);
    if (l < 0.3f) return false;
    e1[0] /= l; e1[1] /= l;
    e0[0] = e1[1]; e0[1] = -e1[0];
    return true;
}
// Local water plane under a hull at (x, y): centre height and slopes along e0 / e1 (v1 LwPlane). ent answers the query
// (its ShipPhysicComponent); hx / hy its half extent.
bool Plane(void* ent, float x, float y, const float e0[2], const float e1[2], float hx, float hy, float* z0, float* s0, float* s1) {
    float hc, a, b, c, d;
    if (!engine::ship::WaterAt(ent, x, y, &hc) || !engine::ship::WaterAt(ent, x + e0[0] * hx, y + e0[1] * hx, &a) ||
        !engine::ship::WaterAt(ent, x - e0[0] * hx, y - e0[1] * hx, &b) || !engine::ship::WaterAt(ent, x + e1[0] * hy, y + e1[1] * hy, &c) ||
        !engine::ship::WaterAt(ent, x - e1[0] * hy, y - e1[1] * hy, &d)) return false;
    *z0 = (2.0f * hc + a + b + c + d) / 6.0f;
    *s0 = (a - b) / (2.0f * hx); *s1 = (c - d) / (2.0f * hy);
    return true;
}
void Extent(void* ent, float* hx, float* hy) { if (!engine::ship::HalfExtent(ent, hx, hy)) { *hx = 5.0f; *hy = 20.0f; } }

struct Hist { uint32_t n = 0; double sum = 0; uint32_t c[kBins] = {}; void Add(float v) { ++n; sum += v; int b = (int)(fabsf(v) / kBinM); c[b < kBins ? b : kBins - 1]++; } };

// ---- sender: our own Jackdaw ---------------------------------------------------------------------------------------
uint64_t g_lastSendUs = 0;
uint32_t s_tx = 0;
Jit      g_selfJ;                         // control: our own Jackdaw as the engine moves it, every frame
uint32_t s_selfFrames = 0, s_selfOver = 0;
void* g_selfPrev = nullptr;
uint64_t g_prevTickUs = 0;
void* g_selfGcl = nullptr; uint64_t g_selfGclTryUs = 0;
int   g_selfSail = -1, g_selfCapt = -1, g_selfAboard = -1;
float g_selfLp[3] = {}; bool g_selfLpHave = false;
uint32_t s_selfDeckFrames = 0, s_selfDeckOver = 0;    // control: our own deck pose's per-frame step while aboard
// the natural keel: our own Jackdaw's height over the local plane under it (running mean since this ship; |rel - mean|)
double g_ownRelSum = 0; uint32_t g_ownRelN = 0; uint32_t g_ownGen = 0;
Hist  g_hOwn;

void* SelfGcl(void* mine, uint64_t nowUs) {
    if (g_selfGcl && mem::ReadOr<uint32_t>((uintptr_t)g_selfGcl + 0xA4, 0) == (uint32_t)(uintptr_t)mine &&
        mem::ReadOr<uint32_t>((uintptr_t)g_selfGcl, 0) == 0x026A34E8u) return g_selfGcl;
    g_selfGcl = nullptr;
    if (nowUs - g_selfGclTryUs < 1000000) return nullptr;
    g_selfGclTryUs = nowUs;
    g_selfGcl = engine::ship::Logic(mine);
    return g_selfGcl;
}

float OwnMeanRel() { return g_ownRelN ? (float)(g_ownRelSum / g_ownRelN) : 0.0f; }

void OwnKeel(void* mine) {
    if (g_ownGen != tick::WorldGen()) { g_ownGen = tick::WorldGen(); g_ownRelSum = 0; g_ownRelN = 0; }
    HookMath::Transform m; float e0[2], e1[2], hx, hy, z0, s0, s1;
    if (!ReadMatrix(mine, m) || m.M33 < 0.7f || !LevelFrame(m, e0, e1)) return;
    Extent(mine, &hx, &hy);
    if (!Plane(mine, m.M41, m.M42, e0, e1, hx, hy, &z0, &s0, &s1)) return;
    const float rel = m.M43 - z0;
    g_ownRelSum += rel; ++g_ownRelN;
    if (g_ownRelN > 120) g_hOwn.Add(rel - OwnMeanRel());   // the mean settles over the first 2 s
}

void Send(uint64_t nowUs, void* mine) {
    float p[3], q[4];
    if (!engine::ship::Pose(mine, p, q)) return;
    if (mine != g_selfPrev) { g_selfJ = Jit{}; g_selfPrev = mine; g_prevTickUs = 0; g_selfGcl = nullptr; g_selfGclTryUs = 0; g_selfLpHave = false; }
    // paired with the previous tick's time, the pairing 4a's natural-ship control was judged with (S-sea-ai, pre-registered
    // before run 14): the engine moved the ship during the last frame, so this read belongs to that tick
    if (g_prevTickUs) { bool over = false; float st = 0; if (JitStep(g_selfJ, p, g_prevTickUs, &over, &st)) { ++s_selfFrames; if (over) ++s_selfOver; } }
    g_prevTickUs = nowUs;
    OwnKeel(mine);
    // deck pose: the player's matrix in the ship's frame, read in this same tick
    uint8_t flags = 0;
    float lp[3] = {}, lq[4] = { 0, 0, 0, 1 };
    HookMath::Transform pm;
    if (engine::avatar::PlayerMatrix(&pm.M11)) {
        float R[3][3]; RotRows(q, R);
        const float pp[3] = { pm.M41, pm.M42, pm.M43 };
        ToLocal(R, p, pp, lp);
        float hx, hy; Extent(mine, &hx, &hy);
        const bool eng = engine::ship::AboardShip() == mine;
        const bool box = fabsf(lp[0]) <= hx + 1.0f && fabsf(lp[1]) <= hy + 1.0f && lp[2] > -2.0f && lp[2] < 40.0f;
        if (eng || box) {
            flags |= kAboard;
            float P[3][3]; Rows(pm, P);
            HookMath::Transform L;
            float* lr[3] = { &L.M11, &L.M21, &L.M31 };
            for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) lr[i][j] = P[i][0] * R[j][0] + P[i][1] * R[j][1] + P[i][2] * R[j][2];
            HookMath::Quaternion lqq; HookMath::FromMatrix(&L, &lqq);
            lq[0] = lqq.x; lq[1] = lqq.y; lq[2] = lqq.z; lq[3] = lqq.w;
            if (g_selfLpHave) {
                const float dx = lp[0] - g_selfLp[0], dy = lp[1] - g_selfLp[1], dz = lp[2] - g_selfLp[2];
                ++s_selfDeckFrames; if (dx * dx + dy * dy + dz * dz > 0.0025f) ++s_selfDeckOver;
            }
            memcpy(g_selfLp, lp, sizeof(g_selfLp)); g_selfLpHave = true;
        } else {
            g_selfLpHave = false;
        }
        const int ab = (flags & kAboard) ? 1 : 0;
        if (ab != g_selfAboard) {
            LOGI("[PeerShip] aboard self %d (engine %d box %d) local %.2f %.2f %.2f half %.1f %.1f host %llu us\n", ab, eng ? 1 : 0,
                 box ? 1 : 0, lp[0], lp[1], lp[2], hx, hy, (unsigned long long)HostAtTick(nowUs));
            g_selfAboard = ab;
        }
    }
    if (void* gcl = SelfGcl(mine, nowUs)) {
        const int s = engine::ship::SailState(gcl), c = engine::ship::CaptainAtWheel(gcl);
        if (s >= 0) flags |= (uint8_t)(kSailKnown | (s << 2));
        if (c >= 0) flags |= (uint8_t)(kCaptKnown | (c ? kCaptAt : 0));
        if (s != g_selfSail) { LOGI("[PeerShip] sail self %d (was %d) host %llu us\n", s, g_selfSail, (unsigned long long)HostAtTick(nowUs)); g_selfSail = s; }
        if (c != g_selfCapt) { LOGI("[PeerShip] captain self %d (was %d) host %llu us\n", c, g_selfCapt, (unsigned long long)HostAtTick(nowUs)); g_selfCapt = c; }
    }
    if (nowUs - g_lastSendUs < kStreamUs) return;
    g_lastSendUs = nowUs;
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const size_t off = net::BeginState(w, HostAtTick(nowUs));
    net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x700001u);
    net::Writer rw(r.data, sizeof(r.data));
    for (float f : p) rw.F32(f);
    for (float f : q) rw.F32(f);
    rw.U8(flags);
    for (float f : lp) rw.F32(f);
    for (float f : lq) rw.F32(f);
    r.kind = wire::kPeerShip; r.mask = 0; r.len = (uint8_t)rw.size();
    net::AddRecord(w, r);
    net::EndCount(w, off, 1);
    if (net::SendState(body, w.size())) ++s_tx;
}

// ---- receiver: the partner's Jackdaw -------------------------------------------------------------------------------
struct FSnap { int64_t t; uint8_t f; };
struct Ghost {
    bool used = false;
    interp::Buffer buf, deck;
    FSnap fr[32] = {}; int fHead = 0, fN = 0; uint8_t lastF = 0;
    uint64_t lastRxUs = 0;
    void* ent = nullptr; uint32_t gen = 0;
    void* comp = nullptr; bool saved = false, driveOff = false;
    bool asked = false; uint64_t askUs = 0;
    Jit aj; float lastW[3] = {}; bool haveW = false; uint64_t lastWUs = 0;
    // 4b-2
    HookMath::Transform deckM; uint64_t deckTick = 0; float deckLp[3] = {}; bool deckLast = false;
    void* gcl = nullptr; uint64_t gclTryUs = 0; int target = -1, applied = -1, ghostSail = -1, ghostCapt = -1; uint64_t lastFightUs = 0;
    float draft = 0; uint64_t dT0 = 0, dTLast = 0; bool dHave = false;
};
Ghost g_g[net::kMaxPeers];
uint32_t s_rx = 0, s_builds = 0, s_removes = 0, s_lost = 0, s_writes = 0, s_ext = 0, s_asks = 0, s_askFail = 0;
uint32_t s_frames = 0, s_over = 0, s_pops = 0;
uint32_t s_deckFrames = 0, s_deckOver = 0, s_deckDrawn = 0, s_aboardRx = 0; double s_deckSum = 0; float s_deckMax = 0;
uint32_t s_sailApplies = 0, s_sailFights = 0, s_sailFail = 0;
uint32_t s_waterApplied = 0, s_waterSkip = 0;
Hist g_hGhost, g_hRaw;   // |ghost keel rel - own mean| (as drawn), |host z - local plane - own mean| (the drive without water)

uint32_t TagOf(uint8_t peer) { return 0x7A100000u | peer; }

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kPeerShip || (r.rec.len != kRecLen && r.rec.len != kRecLenV1) || r.peer >= net::kMaxPeers) return;
    net::Reader rd(r.rec.data, r.rec.len);
    interp::Pose p, d;
    for (float& f : p.pos) f = rd.F32();
    for (float& f : p.quat) f = rd.F32();
    uint8_t flags = 0;
    if (r.rec.len == kRecLen) {
        flags = rd.U8();
        for (float& f : d.pos) f = rd.F32();
        for (float& f : d.quat) f = rd.F32();
    }
    if (!rd.ok()) return;
    Ghost& g = g_g[r.peer];
    g.used = true; g.lastRxUs = net::HostNowUs();
    if (!g.buf.Push((int64_t)r.stampUs, p)) return;
    g.fHead = (g.fHead + 1) % 32; g.fr[g.fHead] = { (int64_t)r.stampUs, flags }; if (g.fN < 32) ++g.fN;
    if (flags & kAboard) { g.deck.Push((int64_t)r.stampUs, d); ++s_aboardRx; }
    else if (g.lastF & kAboard) g.deck.Clear();   // left the deck: a later boarding starts a new track
    g.lastF = flags;
    ++s_rx;
}

// The newest flags stamped at or before T (the ones the delayed pose shows); the oldest when T is before all of them.
uint8_t FlagsAt(const Ghost& g, int64_t T) {
    if (!g.fN) return 0;
    uint8_t oldest = 0;
    for (int k = 0; k < g.fN; ++k) {
        const FSnap& s = g.fr[(g.fHead - k + 32) % 32];
        if (s.t <= T) return s.f;
        oldest = s.f;
    }
    return oldest;
}

void Drop(Ghost& g, bool remove) {
    if (g.ent && g.gen == tick::WorldGen() && engine::ship::IsShip(g.ent) && remove) { engine::ship::Remove(g.ent); ++s_removes; }
    g.ent = nullptr; g.comp = nullptr; g.driveOff = false; g.aj = Jit{}; g.haveW = false; g.lastWUs = 0;
    g.deckLast = false; g.deckTick = 0; g.gcl = nullptr; g.gclTryUs = 0; g.target = g.applied = g.ghostSail = g.ghostCapt = -1; g.dHave = false;
}

void Keep(uint8_t peer, Ghost& g, uint64_t nowUs, void* mine) {
    if (g.ent && (!engine::ship::IsShip(g.ent) || g.gen != tick::WorldGen())) { Drop(g, false); ++s_lost; }   // freed by the engine
    if (net::HostNowUs() - g.lastRxUs > kGoneUs) {   // the partner left its ship (or the link): ours goes too
        if (g.ent) { LOGI("[PeerShip] ghost of peer %u removed: no stream for 5 s\n", peer); Drop(g, true); }
        g.used = false; g.buf.Clear(); g.deck.Clear(); g.fN = 0; g.lastF = 0; g.asked = false;
        return;
    }
    if (g.ent) return;
    uint32_t tag = 0;
    if (void* e = engine::spawnlib::TakeJackdaw(&tag)) {
        if (tag == TagOf(peer)) {
            g.ent = e; g.gen = tick::WorldGen(); g.asked = false; ++s_builds;
            g.driveOff = engine::ship::DriveOff(e, &g.comp, &g.saved);
            float hx = 0, hy = 0; const bool he = engine::ship::HalfExtent(e, &hx, &hy);
            LOGI("[PeerShip] ghost of peer %u built: ent %p class %u drive off %d half extent %d %.2f %.2f\n", peer, e,
                 (unsigned)engine::ship::ClassOf(e), g.driveOff ? 1 : 0, he ? 1 : 0, hx, hy);
            return;
        }
        engine::ship::Remove(e);   // not ours (another tag): no orphan Jackdaw left at its spawn point
    }
    if (g.asked && nowUs - g.askUs > kAskTimeoutUs) { g.asked = false; ++s_askFail; LOGW("[PeerShip] ghost of peer %u: no build in 30 s\n", peer); }
    if (!g.asked && mine && g.buf.Size() >= 2 && nowUs - g.askUs > kAskGapUs) {   // only at sea ourselves (our own Jackdaw exists)
        g.askUs = nowUs;
        if (engine::spawnlib::WantJackdaw(TagOf(peer))) { g.asked = true; ++s_asks; }
    }
}

void* GhostGcl(Ghost& g, uint64_t nowUs) {
    if (g.gcl && mem::ReadOr<uint32_t>((uintptr_t)g.gcl + 0xA4, 0) == (uint32_t)(uintptr_t)g.ent &&
        mem::ReadOr<uint32_t>((uintptr_t)g.gcl, 0) == 0x026A34E8u) return g.gcl;
    g.gcl = nullptr;
    if (nowUs - g.gclTryUs < 1000000) return nullptr;   // sub_1038330 builds a temp list: at most once a second
    g.gclTryUs = nowUs;
    g.gcl = engine::ship::Logic(g.ent);
    return g.gcl;
}

// Local water (v1 LwApply): measure always; with PeerShipWater rewrite m's height (plane + EMA draft) and tilt (plane normal).
void Water(Ghost& g, HookMath::Transform& m, uint64_t nowUs, bool apply) {
    float e0[2], e1[2], hx, hy, z0, s0, s1;
    if (m.M33 < 0.7f || !LevelFrame(m, e0, e1)) { ++s_waterSkip; return; }   // heeled far over (sinking): the partner's pose
    Extent(g.ent, &hx, &hy);
    if (!Plane(g.ent, m.M41, m.M42, e0, e1, hx, hy, &z0, &s0, &s1)) { ++s_waterSkip; return; }
    const float rel = m.M43 - z0;
    if (g_ownRelN > 120) g_hRaw.Add(rel - OwnMeanRel());
    if (!g.dHave) { g.dHave = true; g.draft = rel; g.dT0 = nowUs; g.dTLast = nowUs; }
    else {
        const float dt = (float)(double)(nowUs - g.dTLast) * 1e-6f; g.dTLast = nowUs;
        const float age = (float)(double)(nowUs - g.dT0) * 1e-6f;
        const float tau = 0.5f + (age < 3.5f ? age : 3.5f);
        if (fabsf(rel - g.draft) > 4.0f) g.draft = rel;   // sinking, beached or moved: follow the partner's height
        else if (dt > 0.0f && dt < 1.0f) g.draft += (rel - g.draft) * (dt / (tau + dt));
    }
    if (!apply) return;
    float n[3] = { -(s0 * e0[0] + s1 * e1[0]), -(s0 * e0[1] + s1 * e1[1]), 1.0f };
    { const float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); n[0] /= l; n[1] /= l; n[2] /= l; }
    float f[3]; { const float d = e1[0] * n[0] + e1[1] * n[1]; f[0] = e1[0] - d * n[0]; f[1] = e1[1] - d * n[1]; f[2] = -d * n[2];
                  const float l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]); f[0] /= l; f[1] /= l; f[2] /= l; }
    const float r[3] = { f[1] * n[2] - f[2] * n[1], f[2] * n[0] - f[0] * n[2], f[0] * n[1] - f[1] * n[0] };   // x = y cross z
    m.M11 = r[0]; m.M12 = r[1]; m.M13 = r[2];
    m.M21 = f[0]; m.M22 = f[1]; m.M23 = f[2];
    m.M31 = n[0]; m.M32 = n[1]; m.M33 = n[2];
    m.M43 = z0 + g.draft;
    ++s_waterApplied;
}

void Sails(uint8_t peer, Ghost& g, uint8_t f, uint64_t nowUs) {
    void* gcl = GhostGcl(g, nowUs);
    if (!gcl) return;
    g.ghostSail = engine::ship::SailState(gcl); g.ghostCapt = engine::ship::CaptainAtWheel(gcl);
    if (!(f & kSailKnown) || !Cfg().peerShipSails) return;
    const int want = (f >> 2) & 3;
    if (g.ghostSail == want) {   // nothing to set (a new target the ghost already shows is logged for the judge)
        if (want != g.target) LOGI("[PeerShip] sail ghost %u %d -> %d (read back %d, already) host %llu us\n", peer, g.ghostSail, want,
                                   g.ghostSail, (unsigned long long)HostAtTick(nowUs));
        g.target = want;
        return;
    }
    const bool fight = want == g.target && g.applied == want;   // we set it and the ghost's own logic changed it back
    if (fight && nowUs - g.lastFightUs < kFightGapUs) return;
    if (fight) { ++s_sailFights; g.lastFightUs = nowUs; }
    if (!engine::ship::SetSailState(gcl, (unsigned)want)) { ++s_sailFail; return; }
    const int now = engine::ship::SailState(gcl);
    ++s_sailApplies; g.target = want; g.applied = want;
    LOGI("[PeerShip] sail ghost %u %d -> %d (read back %d%s) host %llu us\n", peer, g.ghostSail, want, now, fight ? ", fight" : "",
         (unsigned long long)HostAtTick(nowUs));
    g.ghostSail = now;
}

void Drive(uint8_t peer, Ghost& g, uint64_t nowUs) {
    if (!g.ent) return;
    float a[3], q[4];
    HookMath::Transform G;
    const bool haveG = g.haveW && ReadMatrix(g.ent, G);
    if (g.haveW && engine::ship::Pose(g.ent, a, q)) {   // the read is the previous frame's write (4a run 13): pair with its time
        bool over = false; float st = 0;
        if (JitStep(g.aj, a, g.lastWUs, &over, &st)) { ++s_frames; if (over) ++s_over; if (st > 1.0f) ++s_pops; }
        // keel as drawn: the hull's height over the local plane under it, against our own Jackdaw's mean
        float e0[2], e1[2], hx, hy, z0, s0, s1;
        if (haveG && G.M33 >= 0.7f && LevelFrame(G, e0, e1) && g_ownRelN > 120) {
            Extent(g.ent, &hx, &hy);
            if (Plane(g.ent, G.M41, G.M42, e0, e1, hx, hy, &z0, &s0, &s1)) g_hGhost.Add(G.M43 - z0 - OwnMeanRel());
        }
    }
    // deck slip: the partner's body as the engine left it, in the ghost's frame as the engine left it, vs the deck pose drawn
    if (g.deckLast && haveG) {
        HookMath::Transform P;
        if (ReadMatrix(avatar::PuppetEntity(peer), P)) {
            float R[3][3]; Rows(G, R);
            const float t[3] = { G.M41, G.M42, G.M43 }, pp[3] = { P.M41, P.M42, P.M43 };
            float la[3]; ToLocal(R, t, pp, la);
            const float dx = la[0] - g.deckLp[0], dy = la[1] - g.deckLp[1], dz = la[2] - g.deckLp[2];
            const float s = sqrtf(dx * dx + dy * dy + dz * dz);
            ++s_deckFrames; s_deckSum += s; if (s > 0.05f) ++s_deckOver; if (s > s_deckMax) s_deckMax = s;
        }
    }
    g.deckLast = false;
    const int64_t T = (int64_t)HostAtTick(nowUs) - (int64_t)Cfg().peerShipDelayMs * 1000;
    interp::Pose p;
    const interp::How how = g.buf.Sample(T, kExtrapUs, p);
    if (how == interp::How::Empty) return;
    if (how == interp::How::Extrap) ++s_ext;
    HookMath::Quaternion qq; qq.x = p.quat[0]; qq.y = p.quat[1]; qq.z = p.quat[2]; qq.w = p.quat[3];
    HookMath::Transform m; HookMath::ToMatrix(&qq, &m);
    m.M41 = p.pos[0]; m.M42 = p.pos[1]; m.M43 = p.pos[2]; m.M44 = 1.0f;
    Water(g, m, nowUs, Cfg().peerShipWater != 0);
    engine::ship::Drive(g.ent, m, true);
    ++s_writes;
    g.lastW[0] = m.M41; g.lastW[1] = m.M42; g.lastW[2] = m.M43; g.haveW = true; g.lastWUs = nowUs;
    const uint8_t f = FlagsAt(g, T);
    // the deck pose at the same T, composed with the pose just written (row vectors: W = Ld x G, pos = t + lp x G)
    interp::Pose d;
    if ((f & kAboard) && g.deck.Sample(T, kExtrapUs, d) != interp::How::Empty) {
        float Gr[3][3]; Rows(m, Gr);
        float Lr[3][3]; RotRows(d.quat, Lr);
        HookMath::Transform W;
        float* wr[3] = { &W.M11, &W.M21, &W.M31 };
        for (int i = 0; i < 3; ++i) for (int k = 0; k < 3; ++k) wr[i][k] = Lr[i][0] * Gr[0][k] + Lr[i][1] * Gr[1][k] + Lr[i][2] * Gr[2][k];
        W.M41 = m.M41 + d.pos[0] * Gr[0][0] + d.pos[1] * Gr[1][0] + d.pos[2] * Gr[2][0];
        W.M42 = m.M42 + d.pos[0] * Gr[0][1] + d.pos[1] * Gr[1][1] + d.pos[2] * Gr[2][1];
        W.M43 = m.M43 + d.pos[0] * Gr[0][2] + d.pos[1] * Gr[1][2] + d.pos[2] * Gr[2][2];
        W.M44 = 1.0f;
        g.deckM = W; g.deckTick = tick::TickCount(); memcpy(g.deckLp, d.pos, sizeof(g.deckLp)); g.deckLast = true;
    }
    Sails(peer, g, f, nowUs);
}

void LineHist(const char* name, const Hist& h) {
    char b[512]; int o = 0;
    for (int k = 0; k < kBins && o < (int)sizeof(b) - 12; ++k) o += snprintf(b + o, sizeof(b) - o, k ? ",%u" : "%u", h.c[k]);
    LOGI("[Stats] peership-water %s n=%u sum=%.3f hist=%s\n", name, h.n, h.sum, b);
}

uint64_t g_lastStatsUs = 0, g_lastTrackUs = 0;

void Tick(void*, uint64_t nowUs) {
    engine::spawnlib::Tick(nowUs);   // once per frame whoever calls it first (sync/ships on the guest, sync/owned)
    void* mine = engine::ship::PlayerShip();
    if (mine) Send(nowUs, mine);
    for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) {
        Ghost& g = g_g[peer];
        if (!g.used || peer == net::SelfId()) continue;
        Keep(peer, g, nowUs, mine);
        Drive(peer, g, nowUs);
    }
    if (nowUs - g_lastTrackUs >= kTrackUs) {   // paired offline: the ghost at host time t vs its sender at t - delay
        g_lastTrackUs = nowUs;
        const uint64_t host = HostAtTick(nowUs);
        float p[3], q[4];
        if (mine && engine::ship::Pose(mine, p, q)) LOGI("[PeerShip] track self pos %.2f %.2f %.2f host %llu us\n", p[0], p[1], p[2], (unsigned long long)host);
        for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer)
            if (g_g[peer].used && g_g[peer].ent && engine::ship::Pose(g_g[peer].ent, p, q))
                LOGI("[PeerShip] track ghost %u pos %.2f %.2f %.2f host %llu us\n", peer, p[0], p[1], p[2], (unsigned long long)host);
    }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        void* ghost = nullptr; const Ghost* gg = nullptr;
        for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) if (g_g[peer].used && g_g[peer].ent) { ghost = g_g[peer].ent; gg = &g_g[peer]; }
        LOGI("[Stats] peership tx=%u rx=%u ghost=%p asks=%u askFail=%u builds=%u removes=%u lost=%u writes=%u ext=%u | jitter frames=%u over15=%u (%.2f%%) pops=%u | self frames=%u over15=%u (%.2f%%)\n",
             s_tx, s_rx, ghost, s_asks, s_askFail, s_builds, s_removes, s_lost, s_writes, s_ext, s_frames, s_over,
             s_frames ? 100.0 * s_over / s_frames : 0.0, s_pops, s_selfFrames, s_selfOver,
             s_selfFrames ? 100.0 * s_selfOver / s_selfFrames : 0.0);
        LOGI("[Stats] peership-aboard deck mode=%d frames=%u over5=%u drawn=%u meanCm=%.2f maxCm=%.1f aboardRx=%u | selfDeck frames=%u over5=%u aboard=%d | "
             "sails self=%d ghost=%d target=%d applies=%u fights=%u fail=%u | captain self=%d ghost=%d | water apply=%d applied=%u skip=%u ownMean=%.3f ownN=%u draft=%.3f\n",
             Cfg().peerShipDeck, s_deckFrames, s_deckOver, s_deckDrawn, s_deckFrames ? 100.0 * s_deckSum / s_deckFrames : 0.0, 100.0 * s_deckMax, s_aboardRx,
             s_selfDeckFrames, s_selfDeckOver, g_selfAboard, g_selfSail, gg ? gg->ghostSail : -1, gg ? gg->target : -1, s_sailApplies,
             s_sailFights, s_sailFail, g_selfCapt, gg ? gg->ghostCapt : -1, Cfg().peerShipWater, s_waterApplied, s_waterSkip, OwnMeanRel(),
             g_ownRelN, gg ? gg->draft : 0.0f);
        LineHist("own", g_hOwn); LineHist("ghost", g_hGhost); LineHist("raw", g_hRaw);
    }
}

}  // namespace

bool DeckMatrix(unsigned char peer, HookMath::Transform* out) {
    if (peer >= net::kMaxPeers || !Cfg().peerShip || !Cfg().peerShipDeck) return false;
    Ghost& g = g_g[peer];
    if (!g.ent || !g.deckLast || g.deckTick != tick::TickCount()) return false;
    *out = g.deckM; ++s_deckDrawn;
    return true;
}

void Init() {
    if (!Cfg().peerShip) return;
    if (!Cfg().aiShips || !Cfg().shipReplay) { LOGE("[PeerShip] needs AiShips=1 and ShipReplay=1 (engine/spawnlib) - off\n"); return; }
    net::OnRecordKind(wire::kPeerShip, &OnRec);
    tick::Register("peership", 245, &Tick);
    LOGI("[PeerShip] on (PeerShipDelayMs %d, deck %d, water %d, sails %d)\n", Cfg().peerShipDelayMs, Cfg().peerShipDeck,
         Cfg().peerShipWater, Cfg().peerShipSails);
}

}  // namespace v2::peership

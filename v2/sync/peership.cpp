// sync/peership (peership.h).
#include "peership.h"
#include "avatar.h"
#include "kinds.h"
#include "shiphit.h"
#include "walkship.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/jit.h"
#include "../core/interp.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../sdk/avatar.h"
#include "../sdk/naval.h"
#include "../sdk/spawn.h"
#include "../net/net.h"

#include <atomic>
#include <intrin.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace v2::peership {
namespace {

constexpr uint64_t kStreamUs = 50000, kStatsUs = 5000000, kTrackUs = 500000, kGoneUs = 5000000;
constexpr uint64_t kAskGapUs = 5000000, kAskTimeoutUs = 30000000;
// the ghost's range from our own ship ([Coop] PeerShipRangeM, default 1150: the engine loses it ~1.25 km away); it is
// built again within 150 m less
float KeepM() { return (float)Cfg().peerShipRangeM; }
// S-sea-defaults run 5: ghosts built at 811-925 m were destroyed by the engine within 0.3 s, three times in 10 s (a build
// every 5 s churns there); a build is asked only within 750 m (the keep range stays PeerShipRangeM)
float AskM() { const float a = (float)Cfg().peerShipRangeM - 150.0f; return a < 750.0f ? a : 750.0f; }
constexpr int64_t  kExtrapUs = 150000;
constexpr uint8_t  kRecLenV1 = 12 + 16;                        // pos + quat (4b drive, S-sea-ghost run 1)
constexpr uint8_t  kRecLen = kRecLenV1 + 1 + 12 + 16 + 1 + 8 + 8;   // + flags + deck pose + sail, steer, speed (4b-2) + hull, max hull
// flags: bit 0 aboard its own ship; bit 1 requested state known; bit 4 captain known, bit 5 CaptainAtWheel
constexpr uint8_t  kAboard = 1, kReqKnown = 2, kCaptKnown = 16, kCaptAt = 32;
constexpr int      kBins = 41;                                   // 0.05 m bins, the last one is >= 2 m
constexpr float    kBinM = 0.05f;

// The same as sync/ships: host time at this tick's start, and the A1 metric (frames over 15 m/s^2 of second difference).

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
void ToLocal(const float R[3][3], const float t[3], const float p[3], float lp[3]) {   // world point p in the frame (R, t)
    const float d[3] = { p[0] - t[0], p[1] - t[1], p[2] - t[2] };
    for (int j = 0; j < 3; ++j) lp[j] = d[0] * R[j][0] + d[1] * R[j][1] + d[2] * R[j][2];
}
bool ReadMatrix(void* ent, HookMath::Transform& m) { return sdk::naval::ship::EntityMatrix(ent, &m); }

// ---- local water (v1 ShipLocalWater, phase1.cpp:9595-9710: plane from five samples, normal tilt) -----------------------
bool LevelFrame(const HookMath::Transform& m, float e0[2], float e1[2]) {   // e1 = its y row flattened, e0 = e1 x Z
    e1[0] = m.M21; e1[1] = m.M22;
    const float l = sqrtf(e1[0] * e1[0] + e1[1] * e1[1]);
    if (l < 0.3f) return false;
    e1[0] /= l; e1[1] /= l;
    e0[0] = e1[1]; e0[1] = -e1[0];
    return true;
}
// The local water plane at (x, y): centre height and slopes along e0 / e1 (v1 LwPlane). q answers the query (its
// ShipPhysicComponent's ocean); hx / hy the half extent of the hull it is for.
bool Plane(void* q, float x, float y, const float e0[2], const float e1[2], float hx, float hy, float* z0, float* s0, float* s1) {
    float hc, a, b, c, d;
    if (!sdk::naval::ship::WaterAt(q, x, y, &hc) || !sdk::naval::ship::WaterAt(q, x + e0[0] * hx, y + e0[1] * hx, &a) ||
        !sdk::naval::ship::WaterAt(q, x - e0[0] * hx, y - e0[1] * hx, &b) || !sdk::naval::ship::WaterAt(q, x + e1[0] * hy, y + e1[1] * hy, &c) ||
        !sdk::naval::ship::WaterAt(q, x - e1[0] * hy, y - e1[1] * hy, &d)) return false;
    *z0 = (2.0f * hc + a + b + c + d) / 6.0f;
    *s0 = (a - b) / (2.0f * hx); *s1 = (c - d) / (2.0f * hy);
    return true;
}
void Extent(void* ent, float* hx, float* hy) { if (!sdk::naval::ship::HalfExtent(ent, hx, hy)) { *hx = 5.0f; *hy = 20.0f; } }

struct Hist { uint32_t n = 0; double sum = 0; uint32_t c[kBins] = {}; void Add(float v) { ++n; sum += v; int b = (int)(fabsf(v) / kBinM); c[b < kBins ? b : kBins - 1]++; } };

// ---- sender: our own Jackdaw ---------------------------------------------------------------------------------------
uint64_t g_lastSendUs = 0;
uint32_t s_tx = 0;
Jit      g_selfJ;                         // control: our own Jackdaw as the engine moves it, every frame
uint32_t s_selfFrames = 0, s_selfOver = 0;
void* g_selfPrev = nullptr;
uint64_t g_prevTickUs = 0;
void* g_selfGcl = nullptr; uint64_t g_selfGclTryUs = 0;
int   g_selfSail = -1, g_selfCapt = -1, g_selfAboard = -1, g_selfGclSail = -2;
sdk::naval::ship::Requested g_selfRaw{ 0, 0.0f, 0.0f };
float g_selfHull = -1.0f, g_selfMaxHull = -1.0f;   // our own Jackdaw's hull (GcLShip +0xD0 / +0xB4), streamed for the ghost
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
    g_selfGcl = sdk::naval::ship::Logic(mine);
    return g_selfGcl;
}

bool  OwnDraftReady() { return g_ownRelN > 120; }   // the mean settles over the first 2 s
float OwnMeanRel() { return g_ownRelN ? (float)(g_ownRelSum / g_ownRelN) : 0.0f; }

void OwnKeel(void* mine) {
    if (g_ownGen != tick::WorldGen()) { g_ownGen = tick::WorldGen(); g_ownRelSum = 0; g_ownRelN = 0; }
    HookMath::Transform m; float e0[2], e1[2], hx, hy, z0, s0, s1;
    if (!ReadMatrix(mine, m) || m.M33 < 0.7f || !LevelFrame(m, e0, e1)) return;
    Extent(mine, &hx, &hy);
    if (!Plane(mine, m.M41, m.M42, e0, e1, hx, hy, &z0, &s0, &s1)) return;
    const float rel = m.M43 - z0;
    g_ownRelSum += rel; ++g_ownRelN;
    if (OwnDraftReady()) g_hOwn.Add(rel - OwnMeanRel());
}

void Send(uint64_t nowUs, void* mine) {
    float p[3], q[4];
    if (!sdk::naval::ship::Pose(mine, p, q)) return;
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
    if (sdk::avatar::PlayerMatrix(&pm.M11)) {
        float R[3][3]; RotRows(q, R);
        const float pp[3] = { pm.M41, pm.M42, pm.M43 };
        ToLocal(R, p, pp, lp);
        float hx, hy; Extent(mine, &hx, &hy);
        const bool eng = sdk::naval::ship::AboardShip() == mine;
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
                 box ? 1 : 0, lp[0], lp[1], lp[2], hx, hy, (unsigned long long)net::HostAtLocal(nowUs));
            g_selfAboard = ab;
        }
    }
    sdk::naval::ship::Requested req{ 0, 0.0f, 0.0f };
    sdk::naval::ship::RequestedRaw(mine, &g_selfRaw);
    if (sdk::naval::ship::GetRequested(mine, &req)) {
        flags |= kReqKnown;
        if ((int)req.sail != g_selfSail) {
            LOGI("[PeerShip] sail self %d (was %d) speed %.2f host %llu us\n", (int)req.sail, g_selfSail, req.speed, (unsigned long long)net::HostAtLocal(nowUs));
            g_selfSail = (int)req.sail;
        }
    }
    if (void* gcl = SelfGcl(mine, nowUs)) {
        const int c = sdk::naval::ship::CaptainAtWheel(gcl);
        g_selfHull = sdk::naval::pvp::Hull(gcl, &g_selfMaxHull);
        const int gs = (int)mem::ReadOr<uint32_t>((uintptr_t)gcl + 0xCC, 0xFFFFFFFFu);   // diagnostics: GcLShip SailState
        if (gs != g_selfGclSail) { LOGI("[PeerShip] gcl sail self %d (was %d) host %llu us\n", gs, g_selfGclSail, (unsigned long long)net::HostAtLocal(nowUs)); g_selfGclSail = gs; }
        if (c >= 0) flags |= (uint8_t)(kCaptKnown | (c ? kCaptAt : 0));
        if (c != g_selfCapt) { LOGI("[PeerShip] captain self %d (was %d) host %llu us\n", c, g_selfCapt, (unsigned long long)net::HostAtLocal(nowUs)); g_selfCapt = c; }
    }
    if (nowUs - g_lastSendUs < kStreamUs) return;
    g_lastSendUs = nowUs;
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const size_t off = net::BeginState(w, net::HostAtLocal(nowUs));
    net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x700001u);
    net::Writer rw(r.data, sizeof(r.data));
    for (float f : p) rw.F32(f);
    for (float f : q) rw.F32(f);
    rw.U8(flags);
    for (float f : lp) rw.F32(f);
    for (float f : lq) rw.F32(f);
    rw.U8((uint8_t)req.sail); rw.F32(req.steer); rw.F32(req.speed);
    rw.F32(g_selfHull); rw.F32(g_selfMaxHull);
    r.kind = wire::kPeerShip; r.mask = 0; r.len = (uint8_t)rw.size();
    net::AddRecord(w, r);
    net::EndCount(w, off, 1);
    if (net::SendState(body, w.size())) ++s_tx;
}

// ---- receiver: the partner's Jackdaw -------------------------------------------------------------------------------
struct FSnap { int64_t t; uint8_t f; sdk::naval::ship::Requested req; };
struct DeckRec { uint64_t planUs; float lp[3]; };
struct Ghost {
    bool used = false;
    interp::Buffer buf, deck;
    FSnap fr[32] = {}; int fHead = 0, fN = 0; uint8_t lastF = 0;
    uint64_t lastRxUs = 0;
    void* ent = nullptr; uint32_t gen = 0;
    void* comp = nullptr; bool saved = false, driveOff = false;
    bool asked = false; uint64_t askUs = 0;
    const char* rebuild = nullptr;                 // [Coop] PeerShipLook: remove at the next Keep (RebuildGhost)
    Jit aj, ajxy; bool haveW = false; uint64_t lastWUs = 0; float dist = -1.0f;
    // 4b-2 deck: the plan handed to the body's own update (sync/avatar), and which writer moved the ghost last frame
    HookMath::Transform deckW, deckG; uint64_t deckTick = 0, deckPlanUs = 0; bool deckReady = false, deckTaken = false;
    bool ownerWrote = false;                       // last frame the body's own update was to write the ghost
    DeckRec dr[8] = {}; int drHead = 0;
    uint64_t lastAppliedSeenUs = 0, lastAppliedTick = 0, fallbackUntil = 0;   // stall detector for the body's own update
    // 4b-2 sails / helm / water
    void* gcl = nullptr; uint64_t gclTryUs = 0; int ghostSail = -1, ghostCapt = -1, target = -1, prevTarget = -1; bool confirmed = true;
    sdk::naval::ship::Requested wrote{ 0, 0.0f, 0.0f }, raw{ 0, 0.0f, 0.0f }; bool haveWrote = false;
    // water: a critically damped second-order follower of the plane height and normal (a hull has inertia; the raw
    // plane carries per-frame noise that the 15 m/s^2 metric sees: 4 mm of second difference at 60 Hz)
    bool spHave = false; float spZ = 0, spVz = 0, spN[3] = { 0, 0, 1 }, spVn[3] = {}; uint64_t spUs = 0;
    float hull = -1.0f, maxHull = -1.0f;      // [Coop] PvpShips: the owner's hull, mirrored onto the ghost
    uintptr_t holdRec = 0; bool heldAlone = false;   // [Coop] PeerShipHold
    int readds = 0; uint64_t readdUs = 0;            // [Coop] PeerShipReAdd
    float waterW = 0.0f; uint64_t waterWUs = 0;      // [Coop] PeerShipWater=2: 0 = the partner's own height, 1 = ours
};
Ghost g_g[net::kMaxPeers];
uint32_t s_holds = 0, s_holdFail = 0, s_heldAlone = 0, s_readds = 0;   // [Coop] PeerShipHold
uint32_t s_engineRemoved = 0;   // [Coop] RemoveOnce: ghosts whose removal the engine queued
uint32_t s_rx = 0, s_builds = 0, s_removes = 0, s_lost = 0, s_writes = 0, s_ext = 0, s_asks = 0, s_askFail = 0;
uint32_t s_frames = 0, s_over = 0, s_pops = 0, s_popsGap = 0, s_framesXY = 0, s_overXY = 0;
uint32_t s_deckFrames = 0, s_deckOver = 0, s_deckDrawn = 0, s_deckOwner = 0, s_deckFallback = 0, s_deckTorn = 0, s_deckStalls = 0, s_aboardRx = 0; double s_deckSum = 0; float s_deckMax = 0;
uint32_t s_sailApplies = 0, s_reqFrames = 0, s_reqHeld = 0, s_reqWrites = 0;
uint32_t s_waterApplied = 0, s_waterSkip = 0, s_qN = 0, s_range = 0; double s_qDiff = 0;

// [Coop] PeerShipSails: ShipPhysicComponent::SetRequestedState (vtable 0x0272D378 slot 98 at 0x0272D500, sub_1CA3BA0,
// thiscall, retn 4: copies the 0x27-byte WatercraftState into +0x300..+0x326; its only xref is that slot) is what the
// ghost's own navigation calls every frame (S-sea-aboard run 3: our direct writes held on 0.2-0.4 % of next ticks). On
// a ghost's component the call goes through with the partner's sail, steering and speed. Any thread: atomics only.
struct ReqSlot { std::atomic<uint32_t> comp{0}, sail{0}; std::atomic<float> steer{0.0f}, speed{0.0f}; std::atomic<uint32_t> on{0}; };
ReqSlot g_rs[net::kMaxPeers];
std::atomic<uint32_t> s_reqHook{0};
using SetReqFn = void(__thiscall*)(void*, const void*);
SetReqFn g_origSetReq = nullptr;
void __fastcall MySetReq(void* self, void*, const uint8_t* st) {
    const uint32_t me = (uint32_t)(uintptr_t)self;
    for (ReqSlot& s : g_rs) {
        if (!s.on.load(std::memory_order_acquire) || s.comp.load(std::memory_order_relaxed) != me) continue;
        alignas(16) uint8_t buf[0x30];
        memcpy(buf, st, 0x27);
        const uint32_t sail = s.sail.load(std::memory_order_relaxed);
        const float steer = s.steer.load(std::memory_order_relaxed), speed = s.speed.load(std::memory_order_relaxed);
        memcpy(buf + 0x14, &sail, 4); memcpy(buf + 0x18, &steer, 4); memcpy(buf + 0x20, &speed, 4);
        s_reqHook.fetch_add(1, std::memory_order_relaxed);
        g_origSetReq(self, buf);
        return;
    }
    g_origSetReq(self, st);
}
Hist g_hGhost, g_hRaw;   // |ghost keel rel - own mean| (as drawn), |partner z - local plane - own mean| (the drive without water)

uint32_t TagOf(uint8_t peer) { return 0x7A100000u | peer; }

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kPeerShip || (r.rec.len != kRecLen && r.rec.len != kRecLenV1) || r.peer >= net::kMaxPeers) return;
    net::Reader rd(r.rec.data, r.rec.len);
    interp::Pose p, d;
    for (float& f : p.pos) f = rd.F32();
    for (float& f : p.quat) f = rd.F32();
    uint8_t flags = 0;
    sdk::naval::ship::Requested req{ 0, 0.0f, 0.0f };
    if (r.rec.len == kRecLen) {
        flags = rd.U8();
        for (float& f : d.pos) f = rd.F32();
        for (float& f : d.quat) f = rd.F32();
        req.sail = rd.U8(); req.steer = rd.F32(); req.speed = rd.F32();
    }
    float hull = -1.0f, maxHull = -1.0f;
    if (r.rec.len == kRecLen) { hull = rd.F32(); maxHull = rd.F32(); }
    if (!rd.ok()) return;
    Ghost& g = g_g[r.peer];
    g.hull = hull; g.maxHull = maxHull;
    g.used = true; g.lastRxUs = net::HostNowUs();
    if (!g.buf.Push((int64_t)r.stampUs, p)) return;
    g.fHead = (g.fHead + 1) % 32; g.fr[g.fHead] = { (int64_t)r.stampUs, flags, req }; if (g.fN < 32) ++g.fN;
    if (flags & kAboard) { g.deck.Push((int64_t)r.stampUs, d); ++s_aboardRx; }
    else if (g.lastF & kAboard) g.deck.Clear();   // left the deck: a later boarding starts a new track
    g.lastF = flags;
    ++s_rx;
}

// The newest flags stamped at or before T (the ones the delayed pose shows); the oldest when T is before all of them.
const FSnap* FlagsAt(const Ghost& g, int64_t T) {
    if (!g.fN) return nullptr;
    const FSnap* oldest = nullptr;
    for (int k = 0; k < g.fN; ++k) {
        const FSnap& s = g.fr[(g.fHead - k + 32) % 32];
        if (s.t <= T) return &s;
        oldest = &s;
    }
    return oldest;
}

ReqSlot& SlotOf(const Ghost& g) { return g_rs[&g - g_g]; }

void Drop(Ghost& g, bool remove) {
    { ReqSlot& s = SlotOf(g); s.on.store(0, std::memory_order_release); s.comp.store(0, std::memory_order_release); }
    sdk::naval::ship::ClearSail((uint32_t)(uintptr_t)g.comp);   // [Coop] ShipSails
    sdk::naval::ship::KeepFarSet((int)(&g - g_g), nullptr);   // before our own removal: the engine may unspawn it again
    sdk::naval::ship::GhostSet((int)(&g - g_g), nullptr);     // [Coop] WalkPartnerShip: no longer a ghost to skip
    sdk::naval::pvp::SetGhost((int)(&g - g_g), nullptr);
    sdk::naval::rules::SetPartnerShip((int)(&g - g_g), nullptr);
    if (g.ent && g.gen == tick::WorldGen() && sdk::naval::ship::IsShip(g.ent) && remove) {
        sdk::naval::rules::RemoveHull(g.ent, Cfg().shipRemoveByRequest != 0, "partner ghost", clock::NowUs()); ++s_removes;
    }
    sdk::naval::ship::Untrack(g.ent);
    if (g.holdRec) { sdk::naval::ship::ReleaseRef(g.holdRec); g.holdRec = 0; }   // [Coop] PeerShipHold: after our own removal
    g.heldAlone = false; g.readds = 0; g.readdUs = 0; g.waterW = 0.0f; g.waterWUs = 0;
    g.ent = nullptr; g.comp = nullptr; g.driveOff = false; g.aj = Jit{}; g.ajxy = Jit{}; g.haveW = false; g.lastWUs = 0;
    g.deckReady = false; g.deckTaken = false; g.deckTick = 0; g.ownerWrote = false;
    g.gcl = nullptr; g.gclTryUs = 0; g.ghostSail = g.ghostCapt = g.target = -1; g.haveWrote = false; g.spHave = false;
    g.lastAppliedSeenUs = 0; g.lastAppliedTick = 0; g.fallbackUntil = 0;
}

// The distance from our own ship to the partner's newest streamed pose (-1: unknown).
float DistToMine(const Ghost& g, void* mine) {
    float p[3], q[4];
    const interp::Snap* s = g.buf.Newest();
    if (!s || !mine || !sdk::naval::ship::Pose(mine, p, q)) return -1.0f;
    const float dx = s->pose.pos[0] - p[0], dy = s->pose.pos[1] - p[1];
    return sqrtf(dx * dx + dy * dy);
}

void Keep(uint8_t peer, Ghost& g, uint64_t nowUs, void* mine) {
    if (g.ent && (!sdk::naval::ship::IsShip(g.ent) || g.gen != tick::WorldGen())) { Drop(g, false); ++s_lost; }   // freed by the engine
    if (g.ent && sdk::naval::ship::RemoveRequested(g.ent)) {   // [Coop] RemoveOnce: removed by the engine (a travel's World sweep)
        LOGI("[PeerShip] ghost of peer %u: the engine queued its removal (%p); forgotten, not removed again\n", peer, g.ent);
        Drop(g, false); ++s_lost; ++s_engineRemoved;
    }
    if (net::HostNowUs() - g.lastRxUs > kGoneUs) {   // the partner left its ship (or the link): ours goes too
        if (g.ent) { LOGI("[PeerShip] ghost of peer %u removed: no stream for 5 s\n", peer); Drop(g, true); }
        g.used = false; g.buf.Clear(); g.deck.Clear(); g.fN = 0; g.lastF = 0; g.asked = false;
        return;
    }
    // range: the engine culls this AI-built Jackdaw ~1.25-1.3 km from our ship (S-sea-aboard run 3: every loss beyond
    // 1245 m, then a rebuild every 5 s); keep it to 1150 m, build it again inside 1000 m
    g.dist = DistToMine(g, mine);
    // [Coop] WalkPartnerShip: a ghost we stand on stays (the engine keeps what its player stands on; ours would drop us)
    if (g.ent && g.dist > KeepM() && !walkship::Riding(peer)) {
        LOGI("[PeerShip] ghost of peer %u removed: %.0f m away (keep %.0f)\n", peer, g.dist, KeepM());
        Drop(g, true); ++s_range; g.rebuild = nullptr;
        return;
    }
    // review 2026-12-05 (S8): not while we stand on it (the drop would drop us too): the rebuild waits until we step off
    if (g.rebuild && !walkship::Riding(peer)) {   // [Coop] PeerShipLook: built with another selection than the partner's latest
        if (g.ent) { LOGI("[PeerShip] ghost of peer %u removed: rebuild (%s)\n", peer, g.rebuild); Drop(g, true); }
        g.rebuild = nullptr;
        return;
    }
    if (g.ent && g.holdRec && !g.heldAlone && sdk::naval::ship::HeldStrong(g.holdRec) == 1) {   // only ours: the engine let it go
        g.heldAlone = true; ++s_heldAlone;
        LOGI("[PeerShip] ghost of peer %u: held by our ref alone (%p, dist %.0f)\n", peer, g.ent, g.dist);
    }
    // [Coop] PeerShipReAdd (live s7: after a travel the engine took the fresh ghost out of the world, +0xD0 0, then let it
    // go; PeerShipHold kept the object but it was not drawn): add it to the current world again, at most 3 times, 2 s apart
    // live s8: a fresh build reads +0xD0 0 for a frame (AddEntity is deferred): only a ghost the engine let go of
    if (g.ent && g.holdRec && g.heldAlone && Cfg().peerShipReAdd && g.gen == tick::WorldGen() && sdk::naval::ship::WorldAdds(g.ent) == 0 &&
        g.readds < 3 && nowUs - g.readdUs > 2000000) {
        g.readdUs = nowUs; ++g.readds;
        const bool ok = sdk::naval::ship::ReAdd(g.ent); if (ok) ++s_readds;
        LOGI("[PeerShip] ghost of peer %u: not in the world (+0xD0 0, strong %u): added again %d (try %d)\n", peer,
             sdk::naval::ship::HeldStrong(g.holdRec), ok ? 1 : 0, g.readds);
    }
    if (g.ent) return;
    uint32_t tag = 0;
    // One finished-Jackdaw slot serves every peer (3+ players): a build for another peer whose ghost asked for it stays
    // for that peer's Keep; only a build nobody is waiting for is a stray.
    if (const uint32_t ready = sdk::spawn::JackdawReady(); ready && ready != TagOf(peer)) {
        for (uint8_t p = 0; p < net::kMaxPeers; ++p) if (p != peer && ready == TagOf(p) && g_g[p].asked && !g_g[p].ent) return;
    }
    if (void* e = sdk::spawn::TakeJackdaw(&tag)) {
        if (tag == TagOf(peer)) {
            g.ent = e; g.gen = tick::WorldGen(); g.asked = false; ++s_builds;
            sdk::naval::ship::Track(e);   // [Coop] RemoveOnce
            if (Cfg().peerShipHold) { g.holdRec = sdk::naval::ship::HoldRef(e); ++(g.holdRec ? s_holds : s_holdFail); }
            g.driveOff = sdk::naval::ship::DriveOff(e, &g.comp, &g.saved);
            sdk::naval::ship::GhostSet((int)(&g - g_g), e);   // PlayerShip / AboardShip skip it ([Coop] WalkPartnerShip)
            float hx = 0, hy = 0; const bool he = sdk::naval::ship::HalfExtent(e, &hx, &hy);
            uint32_t lvt = 0, lent = 0;
            void* lg = sdk::naval::ship::LogicRaw(e, &lvt, &lent);   // run 6: Logic() refused the ghost's answer; what is it?
            LOGI("[PeerShip] ghost of peer %u built: ent %p class %u drive off %d half extent %d %.2f %.2f | logic %p vt %08X +A4 %08X\n", peer, e,
                 (unsigned)sdk::naval::ship::ClassOf(e), g.driveOff ? 1 : 0, he ? 1 : 0, hx, hy, lg, lvt, lent);
            sdk::naval::ship::ProbeRemoveOf(e);   // DevTools: who removes it (S-sea-aboard run 3: lost beyond ~1.25 km)
            if (Cfg().peerShipKeepFar) sdk::naval::ship::KeepFarSet((int)(&g - g_g), e);
            return;
        }
        sdk::naval::rules::RemoveHull(e, Cfg().shipRemoveByRequest != 0, "stray jackdaw", nowUs);   // not ours (another tag): no orphan Jackdaw
    }
    if (g.asked && nowUs - g.askUs > kAskTimeoutUs) { g.asked = false; ++s_askFail; LOGW("[PeerShip] ghost of peer %u: no build in 30 s\n", peer); }
    if (!g.asked && mine && g.buf.Size() >= 2 && nowUs - g.askUs > kAskGapUs && g.dist >= 0.0f && g.dist <= AskM()) {   // at sea ourselves, in range
        g.askUs = nowUs;
        if (sdk::spawn::WantJackdaw(TagOf(peer))) { g.asked = true; ++s_asks; }
        else {   // soak run 2: no rebuild for 90+ s after a travel, silently (no live AI ship spec to build from)
            static uint64_t s_refuseLogUs = 0;
            if (nowUs - s_refuseLogUs > 30000000) {
                s_refuseLogUs = nowUs;
                const sdk::spawn::ShipStats ss = sdk::spawn::GetShips();
                LOGW("[PeerShip] ghost of peer %u: no build asked (spawnlib refused: lib %u libCls %u noSpec %u throttle %u) dist %.0f\n", peer, ss.lib,
                     ss.libCls, ss.noSpec, ss.throttle, g.dist);
            }
        }
    }
}

void* GhostGcl(Ghost& g, uint64_t nowUs) {
    if (g.gcl && mem::ReadOr<uint32_t>((uintptr_t)g.gcl + 0xA4, 0) == (uint32_t)(uintptr_t)g.ent &&
        mem::ReadOr<uint32_t>((uintptr_t)g.gcl, 0) == 0x026A34E8u) return g.gcl;
    g.gcl = nullptr;
    if (nowUs - g.gclTryUs < 1000000) return nullptr;   // sub_1038330 builds a temp list: at most once a second
    g.gclTryUs = nowUs;
    g.gcl = sdk::naval::ship::Logic(g.ent);
    return g.gcl;
}

// Local water: the partner's x, y and heading; height = the local plane under it + our own Jackdaw's measured draft (the
// same class: S-sea-aboard run 1 showed the two copies' waves out of phase, so an EMA of the partner's height over our
// water chased a +-2.5 m mismatch), tilt = the plane normal. q answers the water query (our own ship, else the ghost).
constexpr float kSpringW = 12.566f;   // 2 Hz: ~0.3 m lag on a 2 m, 6 s storm swell; per-frame noise / 200
void SpringStep(float& x, float& v, float target, float dt) { const float a = kSpringW * kSpringW * (target - x) - 2.0f * kSpringW * v; v += a * dt; x += v * dt; }
void Water(Ghost& g, void* q, HookMath::Transform& m, float w, uint64_t nowUs) {
    const bool apply = w > 0.0f;
    const HookMath::Transform m0 = m;
    float e0[2], e1[2], hx, hy, z0, s0, s1;
    if (m.M33 < 0.7f || !LevelFrame(m, e0, e1)) { ++s_waterSkip; return; }   // heeled far over (sinking): the partner's pose
    Extent(g.ent, &hx, &hy);
    if (!Plane(q, m.M41, m.M42, e0, e1, hx, hy, &z0, &s0, &s1)) { ++s_waterSkip; return; }
    if (q != g.ent) {   // do the two hulls' components answer alike? (the ghost's own ocean pointer)
        float a, b;
        if (sdk::naval::ship::WaterAt(q, m.M41, m.M42, &a) && sdk::naval::ship::WaterAt(g.ent, m.M41, m.M42, &b)) { s_qDiff += fabsf(a - b); ++s_qN; }
    }
    if (OwnDraftReady()) g_hRaw.Add(m.M43 - z0 - OwnMeanRel());
    if (!apply || !OwnDraftReady()) return;
    float n[3] = { -(s0 * e0[0] + s1 * e1[0]), -(s0 * e0[1] + s1 * e1[1]), 1.0f };
    { const float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); n[0] /= l; n[1] /= l; n[2] /= l; }
    const float zT = z0 + OwnMeanRel();
    const float dt = g.spHave ? (float)(double)(nowUs - g.spUs) * 1e-6f : 0.0f;
    if (!g.spHave || dt <= 0.0f || dt > 0.1f || fabsf(zT - g.spZ) > 4.0f) {   // first, a stall or a jump: take the target
        g.spHave = true; g.spZ = zT; g.spVz = 0; memcpy(g.spN, n, sizeof(n)); memset(g.spVn, 0, sizeof(g.spVn));
    } else {
        SpringStep(g.spZ, g.spVz, zT, dt);
        for (int k = 0; k < 3; ++k) SpringStep(g.spN[k], g.spVn[k], n[k], dt);
    }
    g.spUs = nowUs;
    { const float l = sqrtf(g.spN[0] * g.spN[0] + g.spN[1] * g.spN[1] + g.spN[2] * g.spN[2]); for (int k = 0; k < 3; ++k) n[k] = g.spN[k] / l; }
    float f[3]; { const float d = e1[0] * n[0] + e1[1] * n[1]; f[0] = e1[0] - d * n[0]; f[1] = e1[1] - d * n[1]; f[2] = -d * n[2];
                  const float l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]); f[0] /= l; f[1] /= l; f[2] /= l; }
    const float r[3] = { f[1] * n[2] - f[2] * n[1], f[2] * n[0] - f[0] * n[2], f[0] * n[1] - f[1] * n[0] };   // x = y cross z
    m.M11 = r[0]; m.M12 = r[1]; m.M13 = r[2];
    m.M21 = f[0]; m.M22 = f[1]; m.M23 = f[2];
    m.M31 = n[0]; m.M32 = n[1]; m.M33 = n[2];
    m.M43 = g.spZ;
    if (w < 1.0f) {   // PeerShipWater=2 easing: between the partner's own pose (m0) and ours, rows re-orthonormalized
        const float v = 1.0f - w;
        float z[3] = { m.M31 * w + m0.M31 * v, m.M32 * w + m0.M32 * v, m.M33 * w + m0.M33 * v };
        float y[3] = { m.M21 * w + m0.M21 * v, m.M22 * w + m0.M22 * v, m.M23 * w + m0.M23 * v };
        float l = sqrtf(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]); for (float& c : z) c /= l;
        const float d = y[0] * z[0] + y[1] * z[1] + y[2] * z[2]; for (int k = 0; k < 3; ++k) y[k] -= d * z[k];
        l = sqrtf(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]); for (float& c : y) c /= l;
        const float x[3] = { y[1] * z[2] - y[2] * z[1], y[2] * z[0] - y[0] * z[2], y[0] * z[1] - y[1] * z[0] };
        m.M11 = x[0]; m.M12 = x[1]; m.M13 = x[2]; m.M21 = y[0]; m.M22 = y[1]; m.M23 = y[2]; m.M31 = z[0]; m.M32 = z[1]; m.M33 = z[2];
        m.M43 = g.spZ * w + m0.M43 * v;
    }
    ++s_waterApplied;
}

// Sails, steering and speed: the partner's RequestedState (engine/ship GetRequested) written into the ghost's every frame.
void Sails(uint8_t peer, Ghost& g, const FSnap* fs, uint64_t nowUs) {
    sdk::naval::ship::Requested now{};
    if (g.haveWrote && sdk::naval::ship::RequestedRaw(g.ent, &now)) {   // did last frame's write hold until this tick?
        ++s_reqFrames; if (now.sail == g.wrote.sail && now.steer == g.wrote.steer && now.speed == g.wrote.speed) ++s_reqHeld;
    }
    g.ghostSail = sdk::naval::ship::RequestedRaw(g.ent, &g.raw) ? (int)g.raw.sail : -1;
    if (void* gcl = GhostGcl(g, nowUs)) {
        g.ghostCapt = sdk::naval::ship::CaptainAtWheel(gcl);
        if (Cfg().pvpShips || Cfg().naval || Cfg().peerShipFire) {   // the ghost takes no local damage (engine/pvp) and shows its owner's hull
            sdk::naval::pvp::SetGhost((int)peer, gcl);
            if (Cfg().naval) sdk::naval::rules::SetPartnerShip((int)peer, g.ent);   // crippled ships near it are kept
            if (g.hull >= 0.0f) sdk::naval::pvp::SetHull(gcl, g.hull);
        }
    }
    g.haveWrote = false;
    if (!fs || !(fs->f & kReqKnown) || !Cfg().peerShipSails || !g.comp || fs->req.sail > 3) return;
    ReqSlot& s = SlotOf(g);   // the SetRequestedState detour substitutes these on the ghost's component
    s.sail.store(fs->req.sail, std::memory_order_relaxed); s.steer.store(fs->req.steer, std::memory_order_relaxed);
    s.speed.store(fs->req.speed, std::memory_order_relaxed);
    s.comp.store((uint32_t)(uintptr_t)g.comp, std::memory_order_relaxed); s.on.store(1, std::memory_order_release);
    ++s_reqWrites; g.wrote = fs->req; g.haveWrote = true;
    if (Cfg().shipSails == 1) sdk::naval::ship::SetSail(g.ent, fs->req.sail);   // [Coop] ShipSails: the GcLShip writer too
    if ((int)fs->req.sail != g.target) { g.prevTarget = g.target; g.target = (int)fs->req.sail; g.confirmed = false; }
    if (!g.confirmed && g.ghostSail == g.target) {   // the ghost's own SetRequestedState call has carried it (the detour)
        LOGI("[PeerShip] sail ghost %u %d -> %d (read back %d) host %llu us\n", peer, g.prevTarget, g.target, g.ghostSail,
             (unsigned long long)net::HostAtLocal(nowUs));
        g.confirmed = true; ++s_sailApplies;
    }
}

void Drive(uint8_t peer, Ghost& g, uint64_t nowUs, void* mine) {
    if (!g.ent) return;
    // the previous frame's writer: the body's own update (it writes the ghost, then the body; its plan time) or this tick
    // The body's own update may be writing right now on another thread (run 4: up to 285 of 300 frames a window read
    // mid-write). Its write is two matrices: wait for it (seqlock retry, bounded), then read.
    unsigned seq1 = 0;
    uint64_t ap = 0, wUs = 0;
    float a[3], q[4];
    HookMath::Transform G, P;
    bool haveG = false, haveP = false, poseOk = false, torn = false;
    for (int attempt = 0; attempt < 64; ++attempt) {
        seq1 = avatar::DeckSeq(peer);
        if (g.ownerWrote && (seq1 & 1u)) { _mm_pause(); continue; }
        ap = avatar::DeckAppliedUs(peer);
        wUs = g.ownerWrote ? ap : g.lastWUs;
        haveG = g.haveW && ReadMatrix(g.ent, G);
        haveP = g.ownerWrote && ReadMatrix(avatar::PuppetEntity(peer), P);
        poseOk = g.haveW && wUs && sdk::naval::ship::Pose(g.ent, a, q);
        torn = g.ownerWrote && avatar::DeckSeq(peer) != seq1;
        if (!torn) break;
        _mm_pause();
    }
    if (g.ownerWrote && ((seq1 & 1u) || torn)) { ++s_deckTorn; haveG = false; wUs = 0; }   // still mid-write: skip this frame
    if (ap != g.lastAppliedSeenUs) { g.lastAppliedSeenUs = ap; g.lastAppliedTick = tick::TickCount(); }
    if (poseOk && wUs) {   // the read is a write's pose: pair it with that write's time
        bool over = false; float st = 0;
        const uint64_t gapUs = g.aj.hist ? wUs - g.aj.t1 : 0;
        if (JitStep(g.aj, a, wUs, &over, &st)) {
            ++s_frames; if (over) ++s_over;
            if (st > 1.0f) { if (gapUs <= 42000) ++s_pops; else ++s_popsGap; }   // P3: between frames (<= 2.5 frames apart)
        }
        const float axy[3] = { a[0], a[1], 0.0f };
        if (JitStep(g.ajxy, axy, wUs, &over, &st)) { ++s_framesXY; if (over) ++s_overXY; }
        // keel as drawn: the hull's height over the local plane under it, against our own Jackdaw's mean
        float e0[2], e1[2], hx, hy, z0, s0, s1;
        if (haveG && G.M33 >= 0.7f && LevelFrame(G, e0, e1) && OwnDraftReady()) {
            Extent(g.ent, &hx, &hy);
            if (Plane(mine ? mine : g.ent, G.M41, G.M42, e0, e1, hx, hy, &z0, &s0, &s1)) g_hGhost.Add(G.M43 - z0 - OwnMeanRel());
        }
    }
    // deck slip: the partner's body as the engine left it, in the ghost's frame as the engine left it, vs the deck pose of
    // the plan the body's own update applied last
    if (g.ownerWrote && haveG && haveP && wUs) {
        const DeckRec* dr = nullptr;
        for (const DeckRec& r : g.dr) if (r.planUs == wUs) { dr = &r; break; }
        if (dr) {
            float R[3][3]; Rows(G, R);
            const float t[3] = { G.M41, G.M42, G.M43 }, pp[3] = { P.M41, P.M42, P.M43 };
            float la[3]; ToLocal(R, t, pp, la);
            const float dx = la[0] - dr->lp[0], dy = la[1] - dr->lp[1], dz = la[2] - dr->lp[2];
            const float s = sqrtf(dx * dx + dy * dy + dz * dz);
            ++s_deckFrames; s_deckSum += s; if (s > 0.05f) ++s_deckOver; if (s > s_deckMax) s_deckMax = s;
        }
    }
    const int64_t T = (int64_t)net::HostAtLocal(nowUs) - (int64_t)Cfg().peerShipDelayMs * 1000;
    interp::Pose p;
    const interp::How how = g.buf.Sample(T, kExtrapUs, p);
    if (how == interp::How::Empty) { g.ownerWrote = false; g.deckReady = false; return; }
    if (how == interp::How::Extrap) ++s_ext;
    HookMath::Quaternion qq; qq.x = p.quat[0]; qq.y = p.quat[1]; qq.z = p.quat[2]; qq.w = p.quat[3];
    HookMath::Transform m; HookMath::ToMatrix(&qq, &m);
    m.M41 = p.pos[0]; m.M42 = p.pos[1]; m.M43 = p.pos[2]; m.M44 = 1.0f;
    const FSnap* fs = FlagsAt(g, T);
    // [Coop] PeerShipWater=2 (krys, live s10): our local sea height only while the partner is at its helm (streamed
    // kCaptKnown | kCaptAt); off the helm the ghost keeps the partner's own height. Eased over 1 s both ways.
    float waterW = Cfg().peerShipWater == 1 ? 1.0f : 0.0f;
    if (Cfg().peerShipWater == 2) {
        const bool want = fs && (fs->f & kCaptKnown) && (fs->f & kCaptAt);
        const float dt = g.waterWUs && nowUs > g.waterWUs ? (float)(double)(nowUs - g.waterWUs) * 1e-6f : 0.0f;
        g.waterWUs = nowUs;
        g.waterW = want ? fminf(1.0f, g.waterW + dt) : fmaxf(0.0f, g.waterW - dt);
        waterW = g.waterW;
    }
    Water(g, mine ? mine : g.ent, m, waterW, nowUs);
    // the deck pose at the same T, composed with the ghost pose (row vectors: W = Ld x G, pos = t + lp x G)
    interp::Pose d;
    bool deck = false;
    HookMath::Transform W;
    if (Cfg().peerShipDeck && fs && (fs->f & kAboard) && avatar::PuppetEntity(peer) && g.deck.Sample(T, kExtrapUs, d) != interp::How::Empty) {
        float Gr[3][3]; Rows(m, Gr);
        float Lr[3][3]; RotRows(d.quat, Lr);
        float* wr[3] = { &W.M11, &W.M21, &W.M31 };
        for (int i = 0; i < 3; ++i) for (int k = 0; k < 3; ++k) wr[i][k] = Lr[i][0] * Gr[0][k] + Lr[i][1] * Gr[1][k] + Lr[i][2] * Gr[2][k];
        W.M41 = m.M41 + d.pos[0] * Gr[0][0] + d.pos[1] * Gr[1][0] + d.pos[2] * Gr[2][0];
        W.M42 = m.M42 + d.pos[0] * Gr[0][1] + d.pos[1] * Gr[1][1] + d.pos[2] * Gr[2][1];
        W.M43 = m.M43 + d.pos[0] * Gr[0][2] + d.pos[1] * Gr[1][2] + d.pos[2] * Gr[2][2];
        W.M44 = 1.0f;
        deck = true;
    }
    // the writer this frame: the body's own update (it may run before or after this tick: S-sea-aboard run 2 host, 46 %
    // of plans not yet applied at the next tick), unless it applied no plan for 10 ticks; then this tick, for 1 s
    const uint64_t tc = tick::TickCount();
    if (g.ownerWrote && tc - g.lastAppliedTick >= 10) {
        g.fallbackUntil = tc + 60; ++s_deckStalls;
        LOGW("[PeerShip] ghost of peer %u: the body's own update applied no plan for 10 ticks, this tick writes the ghost for 1 s\n", peer);
    }
    // [Coop] WalkPartnerShip: a ghost we ride is written by this tick only (the body's update runs on another thread, and
    // the write moves our CharacterController through the ghost's physics hierarchy)
    const bool ownerOk = deck && tc >= g.fallbackUntil && !walkship::Riding(peer);
    if (ownerOk && !g.ownerWrote) g.lastAppliedTick = tc;   // a fresh start for the stall count
    if (deck) {
        g.deckW = W; g.deckTick = tick::TickCount(); g.deckReady = true; g.deckTaken = false;
        g.deckPlanUs = nowUs;
        g.drHead = (g.drHead + 1) % 8; g.dr[g.drHead].planUs = nowUs; memcpy(g.dr[g.drHead].lp, d.pos, sizeof(g.dr[g.drHead].lp));
    } else {
        g.deckReady = false;
    }
    if (deck && ownerOk) {
        g.deckG = m; g.ownerWrote = true; ++s_deckOwner;
    } else {
        sdk::naval::ship::Drive(g.ent, m, true);
        if (Cfg().walkPartnerShip) walkship::AfterGhostWrite(peer, g.ent);
        g.deckG = HookMath::Transform{}; g.ownerWrote = false; g.lastWUs = nowUs;
        if (deck) ++s_deckFallback;
    }
    ++s_writes; g.haveW = true;
    Sails(peer, g, fs, nowUs);
}

void LineHist(const char* name, const Hist& h) {
    char b[512]; int o = 0;
    for (int k = 0; k < kBins && o < (int)sizeof(b) - 12; ++k) o += snprintf(b + o, sizeof(b) - o, k ? ",%u" : "%u", h.c[k]);
    LOGI("[Stats] peership-water %s n=%u sum=%.3f hist=%s\n", name, h.n, h.sum, b);
}

// ---- [Coop] PvpShips: our hits on a partner's ghost go to its owner; the partner's hits on our ship are replayed here --
struct PvpIn { uint8_t peer; sdk::naval::pvp::Hit h; };
PvpIn    g_pin[16]; int g_pinN = 0;
uint32_t s_pvpTx = 0, s_pvpTxFail = 0, s_pvpRx = 0, s_pvpApplied = 0, s_pvpApplyFail = 0, s_pvpTest = 0;
uint64_t g_pvpTestUs = 0;

void SendHit(uint8_t peer, const sdk::naval::pvp::Hit& h, const char* what, uint64_t nowUs) {
    net::Event e; e.type = wire::kPvpHit; e.netId = 0;
    net::Writer w(e.data, sizeof(e.data));
    shiphit::Write(w, h);
    e.len = (uint8_t)w.size();
    const bool ok = net::PostEvent(peer, e);
    if (ok) ++s_pvpTx; else ++s_pvpTxFail;
    LOGI("[Pvp] %s to peer %u: ammo %u collided %u flags %u damage %.1f volley %08X pos %.1f %.1f %.1f ok %d host %llu us\n", what, peer,
         h.ammo, h.collided, h.flags, h.damage, h.volley, h.pos[0], h.pos[1], h.pos[2], ok ? 1 : 0, (unsigned long long)net::HostAtLocal(nowUs));
}

void OnPvpHit(const net::InEvent& in) {
    if (in.ev.type != wire::kPvpHit || in.peer >= net::kMaxPeers || !Cfg().pvpShips) return;
    net::Reader r(in.ev.data, in.ev.len);
    sdk::naval::pvp::Hit h{};
    if (!shiphit::Read(r, h)) return;
    ++s_pvpRx;
    if (g_pinN < 16) g_pin[g_pinN++] = PvpIn{ in.peer, h };
}

void PvpTick(uint64_t nowUs, void* mine) {
    sdk::naval::pvp::SetSelf(mine);
    int slot = 0; sdk::naval::pvp::Hit h{};
    while (sdk::naval::pvp::TakeHit(&slot, &h)) SendHit((uint8_t)slot, h, "hit sent", nowUs);   // our cannon hit their ghost
#ifdef AC4COOP_DEVTOOLS
    // [Dev] PvpTestHitSec: the host sends a synthetic hit on each partner's ghost every N s (S-sea-pvp), built the way the
    // engine builds its own override hit (sub_1228720 0x1228A86..0x1228AE6: +0x154 1, +0x40 damage, +0x54 1.0, +0x50 12,
    // +0x4C left at the ctor's 7): 3 % of the partner's streamed max hull, before its armour
    if (const int sec = Cfg().devPvpTestHitSec; sec > 0 && net::IsHost() && mine) {
        if (!g_pvpTestUs) g_pvpTestUs = nowUs;
        if (nowUs - g_pvpTestUs >= (uint64_t)sec * 1000000) {
            g_pvpTestUs = nowUs;
            for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) {
                Ghost& g = g_g[peer];
                float gp[3], gq[4], mp[3], mq[4];
                if (!g.used || !g.ent || g.maxHull <= 0.0f || !sdk::naval::ship::Pose(g.ent, gp, gq) || !sdk::naval::ship::Pose(mine, mp, mq)) continue;
                sdk::naval::pvp::Hit t{};
                float d[3] = { gp[0] - mp[0], gp[1] - mp[1], 0.0f };
                const float l = sqrtf(d[0] * d[0] + d[1] * d[1]);
                if (l < 1.0f) continue;
                for (int k = 0; k < 3; ++k) { t.pos[k] = gp[k]; t.dir[k] = d[k] / l; t.normal[k] = -d[k] / l; }
                t.pos[2] += 2.0f;
                t.collided = 7; t.ammo = 12; t.crewSide = -1; t.flags = 4; t.damage = 0.03f * g.maxHull; t.modifier = 1.0f;
                t.volley = 0x7E570000u + (++s_pvpTest);
                SendHit(peer, t, "test hit sent", nowUs);
            }
        }
    }
#endif
    for (int i = 0; i < g_pinN; ++i) {   // the partner hit our ship on their copy: the engine's own event on ours
        const PvpIn& in = g_pin[i];
        void* attacker = g_g[in.peer].ent;   // our ghost of them stands for their ship
        const bool ok = mine && attacker && sdk::naval::pvp::Apply(mine, attacker, in.h);
        if (ok) ++s_pvpApplied; else ++s_pvpApplyFail;
        LOGI("[Pvp] hit applied from peer %u: ammo %u volley %08X ok %d (attacker %p) hull %.1f host %llu us\n", in.peer, in.h.ammo,
             in.h.volley, ok ? 1 : 0, attacker, g_selfHull, (unsigned long long)net::HostAtLocal(nowUs));
    }
    g_pinN = 0;
}

uint64_t g_lastStatsUs = 0, g_lastTrackUs = 0;

// The keep-far / remove probe lines: the distance of the lowest partner's ghost (two players: the one partner's, as the
// old g_g[0]-else-g_g[1] read gave).
float FirstGhostDist() {
    for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) if (g_g[peer].used && peer != net::SelfId()) return g_g[peer].dist;
    return g_g[1].dist;
}

void Tick(void*, uint64_t nowUs) {
    sdk::spawn::Tick(nowUs);   // once per frame whoever calls it first (sync/ships on the guest, sync/owned)
    void* mine = sdk::naval::ship::PlayerShip();
    if (mine) Send(nowUs, mine);
    if (Cfg().pvpShips) PvpTick(nowUs, mine);
    for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) {
        Ghost& g = g_g[peer];
        if (!g.used || peer == net::SelfId()) continue;
        Keep(peer, g, nowUs, mine);
        Drive(peer, g, nowUs, mine);
    }
    if (nowUs - g_lastTrackUs >= kTrackUs) {   // paired offline: the ghost at host time t vs its sender at t - delay
        g_lastTrackUs = nowUs;
        const uint64_t host = net::HostAtLocal(nowUs);
        float p[3], q[4];
        if (mine && sdk::naval::ship::Pose(mine, p, q)) LOGI("[PeerShip] track self pos %.2f %.2f %.2f host %llu us hull %.1f\n", p[0], p[1], p[2], (unsigned long long)host, g_selfHull);
        for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer)
            if (g_g[peer].used && g_g[peer].ent && sdk::naval::ship::Pose(g_g[peer].ent, p, q))
                LOGI("[PeerShip] track ghost %u pos %.2f %.2f %.2f host %llu us dist %.0f hull %.1f\n", peer, p[0], p[1], p[2], (unsigned long long)host, g_g[peer].dist,
                     g_g[peer].gcl ? sdk::naval::pvp::Hull(g_g[peer].gcl, nullptr) : -1.0f);
        // the wheel: does our own wheel entity turn at entity level with our steering? (its handle at GcLShip+0x8E4,
        // the cache sub_1211A10 fills - GcLShip vtable slot +0xA0; pure reads). Local rotation in our ship's frame.
        if (void* gcl = mine ? SelfGcl(mine, nowUs) : nullptr) {
            HookMath::Transform S, W;
            void* wheel = sdk::naval::ship::WheelOf(gcl);
            if (wheel && ReadMatrix(mine, S) && ReadMatrix(wheel, W)) {
                float R[3][3], Wr[3][3]; Rows(S, R); Rows(W, Wr);
                HookMath::Transform L;   // Wr x R^T
                float* lr[3] = { &L.M11, &L.M21, &L.M31 };
                for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) lr[i][j] = Wr[i][0] * R[j][0] + Wr[i][1] * R[j][1] + Wr[i][2] * R[j][2];
                HookMath::Quaternion lq; HookMath::FromMatrix(&L, &lq);
                const float t[3] = { S.M41, S.M42, S.M43 }, wp[3] = { W.M41, W.M42, W.M43 };
                float lp[3]; ToLocal(R, t, wp, lp);
                LOGI("[PeerShip] wheel self %p local %.2f %.2f %.2f q %.4f %.4f %.4f %.4f steer %.3f host %llu us\n", wheel, lp[0], lp[1], lp[2],
                     lq.x, lq.y, lq.z, lq.w, g_selfRaw.steer, (unsigned long long)host);
            }
        }
        uint32_t kc = 0, kn = 0;
        if (sdk::naval::ship::KeepFarTake(&kc, &kn))
            LOGI("[PeerShip] keep far: refused %u unspawns of the ghost (first caller %08X) dist %.0f\n", kn, kc,
                 FirstGhostDist());
        uint32_t fr[10];
        if (sdk::naval::ship::TakeRemoveProbe(fr))
            LOGW("[PeerShip] ghost world-removed (0x005A8AC0) from %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X dist %.0f\n", fr[0], fr[1],
                 fr[2], fr[3], fr[4], fr[5], fr[6], fr[7], fr[8], fr[9], FirstGhostDist());
        if (sdk::naval::ship::TakeDtorProbe(fr))
            LOGW("[PeerShip] ghost destroyed from %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X dist %.0f\n", fr[0], fr[1],
                 fr[2], fr[3], fr[4], fr[5], fr[6], fr[7], fr[8], fr[9], FirstGhostDist());
    }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        void* ghost = nullptr; const Ghost* gg = nullptr;
        for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) if (g_g[peer].used && g_g[peer].ent) { ghost = g_g[peer].ent; gg = &g_g[peer]; }
        float dist = -1.0f;
        for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) if (g_g[peer].used && peer != net::SelfId()) dist = g_g[peer].dist;
        LOGI("[Stats] peership tx=%u rx=%u ghost=%p asks=%u askFail=%u builds=%u removes=%u lost=%u engineRemoved=%u writes=%u ext=%u | jitter frames=%u over15=%u (%.2f%%) pops=%u | self frames=%u over15=%u (%.2f%%) | xy frames=%u over15=%u | dist=%.0f range=%u popsGap=%u | hold %u fail %u alone %u readd %u\n",
             s_tx, s_rx, ghost, s_asks, s_askFail, s_builds, s_removes, s_lost, s_engineRemoved, s_writes, s_ext, s_frames, s_over,
             s_frames ? 100.0 * s_over / s_frames : 0.0, s_pops, s_selfFrames, s_selfOver,
             s_selfFrames ? 100.0 * s_selfOver / s_selfFrames : 0.0, s_framesXY, s_overXY, dist, s_range, s_popsGap, s_holds, s_holdFail, s_heldAlone, s_readds);
        {   // ship spec deaths under our live requests ([Coop] OwnedSpecRedirect; S-capture run 2 crash): logged when they change
            const sdk::spawn::ShipStats ss = sdk::spawn::GetShips();
            static uint32_t s_lastSpec = 0;
            const uint32_t sum = ss.redir + ss.redirFail + ss.redirOwned;
            if (sum != s_lastSpec) {
                s_lastSpec = sum;
                LOGI("[PeerShip] spec deaths under our ship requests: owned %u redirected %u failed %u (OwnedSpecRedirect %d)\n", ss.redirOwned,
                     ss.redir, ss.redirFail, Cfg().ownedSpecRedirect);
            }
        }
        LOGI("[Stats] peership-aboard deck mode=%d frames=%u over5=%u drawn=%u meanCm=%.2f maxCm=%.1f aboardRx=%u owner=%u fallback=%u | selfDeck frames=%u over5=%u aboard=%d | "
             "sails self=%d ghost=%d target=%d applies=%u held=%u of %u writes=%u | captain self=%d ghost=%d | water apply=%d applied=%u skip=%u ownMean=%.3f ownN=%u qdiff=%.3f | "
             "torn=%u stalls=%u ghostRaw %08X %.3f %.3f selfRaw %08X %.3f %.3f selfGcl %d hook=%u\n",
             Cfg().peerShipDeck, s_deckFrames, s_deckOver, s_deckDrawn, s_deckFrames ? 100.0 * s_deckSum / s_deckFrames : 0.0, 100.0 * s_deckMax, s_aboardRx,
             s_deckOwner, s_deckFallback, s_selfDeckFrames, s_selfDeckOver, g_selfAboard, g_selfSail, gg ? gg->ghostSail : -1, gg ? gg->target : -1,
             s_sailApplies, s_reqHeld, s_reqFrames, s_reqWrites, g_selfCapt, gg ? gg->ghostCapt : -1, Cfg().peerShipWater, s_waterApplied,
             s_waterSkip, OwnMeanRel(), g_ownRelN, s_qN ? s_qDiff / s_qN : 0.0, s_deckTorn, s_deckStalls,
             gg ? gg->raw.sail : 0u, gg ? gg->raw.steer : 0.0f, gg ? gg->raw.speed : 0.0f, g_selfRaw.sail, g_selfRaw.steer, g_selfRaw.speed, g_selfGclSail,
             s_reqHook.load(std::memory_order_relaxed));
        LineHist("own", g_hOwn); LineHist("ghost", g_hGhost); LineHist("raw", g_hRaw);
        if (Cfg().pvpShips) {
            const sdk::naval::pvp::Stats ps = sdk::naval::pvp::GetStats();
            LOGI("[Stats] pvp ghostEvents=%u captured=%u dropped=%u tx=%u txFail=%u rx=%u applied=%u applyFail=%u test=%u | hull self %.1f/%.1f ghost %.1f stream %.1f/%.1f\n",
                 ps.ghostEvents, ps.captured, ps.dropped, s_pvpTx, s_pvpTxFail, s_pvpRx, s_pvpApplied, s_pvpApplyFail, s_pvpTest, g_selfHull,
                 g_selfMaxHull, gg && gg->gcl ? sdk::naval::pvp::Hull(gg->gcl, nullptr) : -1.0f, gg ? gg->hull : -1.0f, gg ? gg->maxHull : -1.0f);
        }
    }
}

}  // namespace

void* GhostEntity(unsigned char peer) {
    if (peer >= net::kMaxPeers || peer == net::SelfId()) return nullptr;
    const Ghost& g = g_g[peer];
    return g.used && g.ent && g.gen == tick::WorldGen() && sdk::naval::ship::IsShip(g.ent) ? g.ent : nullptr;
}

bool RebuildGhost(unsigned char peer, const char* why) {
    if (!GhostEntity(peer)) return false;
    g_g[peer].rebuild = why ? why : "?";
    return true;
}

bool GhostHull(unsigned char peer, float* hull, float* maxHull) {
    if (peer >= net::kMaxPeers || !g_g[peer].used || g_g[peer].maxHull <= 0.0f) return false;
    if (hull) *hull = g_g[peer].hull;
    if (maxHull) *maxHull = g_g[peer].maxHull;
    return true;
}

bool DeckPlan(unsigned char peer, HookMath::Transform* puppet, void** ghost, HookMath::Transform* ghostM, uint64_t* planUs) {
    if (peer >= net::kMaxPeers || !Cfg().peerShip || !Cfg().peerShipDeck) return false;
    Ghost& g = g_g[peer];
    if (!g.ent || !g.deckReady || g.deckTick != tick::TickCount()) return false;
    *puppet = g.deckW;
    *ghost = g.ownerWrote ? g.ent : nullptr;   // null: this tick wrote the ghost itself (fallback), the body only
    *ghostM = g.deckG; *planUs = g.deckPlanUs;
    g.deckTaken = true; ++s_deckDrawn;
    return true;
}

void Init() {
    if (!Cfg().peerShip) return;
    if (!Cfg().aiShips || !Cfg().shipReplay) { LOGE("[PeerShip] needs AiShips=1 and ShipReplay=1 (engine/spawnlib) - off\n"); return; }
    if (Cfg().peerShipSails &&
        !hooks::PointerSlot("peership", "SetRequestedState", (void**)0x0272D500u, (void*)&MySetReq, (void**)&g_origSetReq, 0x01CA3BA0u))
        LOGE("[PeerShip] SetRequestedState slot refused: the ghost's sails stay its own\n");
    if (sdk::naval::ship::InstallRemoveProbe()) LOGI("[PeerShip] world-remove probe on (DevTools)\n");
    if (Cfg().peerShipKeepFar && !sdk::naval::ship::InstallKeepFar()) LOGE("[PeerShip] keep-far detour refused: the engine unspawns the ghost ~1.3 km out\n");
    if (Cfg().pvpShips || Cfg().naval || Cfg().peerShipFire) {   // either: the ghost's hull is its owner's (engine/pvp detour)
        sdk::naval::pvp::SetPvp(Cfg().pvpShips != 0);
        if (sdk::naval::pvp::InstallOnce()) LOGI("[Pvp] on (pvp %d naval %d fire %d): hits on a partner's ghost go to its owner (ship damage handler 0x012295A0)\n",
                                             Cfg().pvpShips, Cfg().naval, Cfg().peerShipFire);
        else LOGE("[Pvp] ship damage handler detour refused: no PvP, no naval hits\n");
        if (Cfg().pvpShips) net::OnEventType(wire::kPvpHit, &OnPvpHit);
    }
    net::OnRecordKind(wire::kPeerShip, &OnRec);
    tick::Register("peership", 245, &Tick);
    LOGI("[PeerShip] on (PeerShipDelayMs %d, deck %d, water %d, sails %d)\n", Cfg().peerShipDelayMs, Cfg().peerShipDeck,
         Cfg().peerShipWater, Cfg().peerShipSails);
}

}  // namespace v2::peership

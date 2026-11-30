// sync/peership (peership.h).
#include "peership.h"
#include "kinds.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/interp.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/ship.h"
#include "../engine/spawnlib.h"
#include "../net/net.h"

#include <cmath>
#include <cstring>

namespace v2::peership {
namespace {

constexpr uint64_t kStreamUs = 50000, kStatsUs = 5000000, kTrackUs = 500000, kGoneUs = 5000000;
constexpr uint64_t kAskGapUs = 5000000, kAskTimeoutUs = 30000000;
constexpr int64_t  kExtrapUs = 150000;
constexpr uint8_t  kRecLen = 12 + 16;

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

// ---- sender: our own Jackdaw ---------------------------------------------------------------------------------------
uint64_t g_lastSendUs = 0;
uint32_t s_tx = 0;
Jit      g_selfJ;                         // control: our own Jackdaw as the engine moves it, every frame
uint32_t s_selfFrames = 0, s_selfOver = 0;
void* g_selfPrev = nullptr;
uint64_t g_prevTickUs = 0;

void Send(uint64_t nowUs, void* mine) {
    float p[3], q[4];
    if (!engine::ship::Pose(mine, p, q)) return;
    if (mine != g_selfPrev) { g_selfJ = Jit{}; g_selfPrev = mine; g_prevTickUs = 0; }
    // paired with the previous tick's time, the pairing 4a's natural-ship control was judged with (S-sea-ai, pre-registered
    // before run 14): the engine moved the ship during the last frame, so this read belongs to that tick
    if (g_prevTickUs) { bool over = false; float st = 0; if (JitStep(g_selfJ, p, g_prevTickUs, &over, &st)) { ++s_selfFrames; if (over) ++s_selfOver; } }
    g_prevTickUs = nowUs;
    if (nowUs - g_lastSendUs < kStreamUs) return;
    g_lastSendUs = nowUs;
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const size_t off = net::BeginState(w, HostAtTick(nowUs));
    net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x700001u);
    net::Writer rw(r.data, sizeof(r.data));
    for (float f : p) rw.F32(f);
    for (float f : q) rw.F32(f);
    r.kind = wire::kPeerShip; r.mask = 0; r.len = (uint8_t)rw.size();
    net::AddRecord(w, r);
    net::EndCount(w, off, 1);
    if (net::SendState(body, w.size())) ++s_tx;
}

// ---- receiver: the partner's Jackdaw -------------------------------------------------------------------------------
struct Ghost {
    bool used = false;
    interp::Buffer buf;
    uint64_t lastRxUs = 0;
    void* ent = nullptr; uint32_t gen = 0;
    void* comp = nullptr; bool saved = false, driveOff = false;
    bool asked = false; uint64_t askUs = 0;
    Jit aj; float lastW[3] = {}; bool haveW = false; uint64_t lastWUs = 0;
};
Ghost g_g[net::kMaxPeers];
uint32_t s_rx = 0, s_builds = 0, s_removes = 0, s_lost = 0, s_writes = 0, s_ext = 0, s_asks = 0, s_askFail = 0;
uint32_t s_frames = 0, s_over = 0, s_pops = 0;

uint32_t TagOf(uint8_t peer) { return 0x7A100000u | peer; }

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kPeerShip || r.rec.len != kRecLen || r.peer >= net::kMaxPeers) return;
    net::Reader rd(r.rec.data, r.rec.len);
    interp::Pose p;
    for (float& f : p.pos) f = rd.F32();
    for (float& f : p.quat) f = rd.F32();
    if (!rd.ok()) return;
    Ghost& g = g_g[r.peer];
    g.used = true; g.lastRxUs = net::HostNowUs();
    g.buf.Push((int64_t)r.stampUs, p);
    ++s_rx;
}

void Drop(Ghost& g, bool remove) {
    if (g.ent && g.gen == tick::WorldGen() && engine::ship::IsShip(g.ent) && remove) { engine::ship::Remove(g.ent); ++s_removes; }
    g.ent = nullptr; g.comp = nullptr; g.driveOff = false; g.aj = Jit{}; g.haveW = false; g.lastWUs = 0;
}

void Keep(uint8_t peer, Ghost& g, uint64_t nowUs, void* mine) {
    if (g.ent && (!engine::ship::IsShip(g.ent) || g.gen != tick::WorldGen())) { Drop(g, false); ++s_lost; }   // freed by the engine
    if (net::HostNowUs() - g.lastRxUs > kGoneUs) {   // the partner left its ship (or the link): ours goes too
        if (g.ent) { LOGI("[PeerShip] ghost of peer %u removed: no stream for 5 s\n", peer); Drop(g, true); }
        g.used = false; g.buf.Clear(); g.asked = false;
        return;
    }
    if (g.ent) return;
    uint32_t tag = 0;
    if (void* e = engine::spawnlib::TakeJackdaw(&tag)) {
        if (tag == TagOf(peer)) {
            g.ent = e; g.gen = tick::WorldGen(); g.asked = false; ++s_builds;
            g.driveOff = engine::ship::DriveOff(e, &g.comp, &g.saved);
            LOGI("[PeerShip] ghost of peer %u built: ent %p class %u drive off %d\n", peer, e, (unsigned)engine::ship::ClassOf(e), g.driveOff ? 1 : 0);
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

void Drive(Ghost& g, uint64_t nowUs) {
    if (!g.ent) return;
    float a[3], q[4];
    if (g.haveW && engine::ship::Pose(g.ent, a, q)) {   // the read is the previous frame's write (4a run 13): pair with its time
        bool over = false; float st = 0;
        if (JitStep(g.aj, a, g.lastWUs, &over, &st)) { ++s_frames; if (over) ++s_over; if (st > 1.0f) ++s_pops; }
    }
    const int64_t T = (int64_t)HostAtTick(nowUs) - (int64_t)Cfg().peerShipDelayMs * 1000;
    interp::Pose p;
    const interp::How how = g.buf.Sample(T, kExtrapUs, p);
    if (how == interp::How::Empty) return;
    if (how == interp::How::Extrap) ++s_ext;
    HookMath::Quaternion qq; qq.x = p.quat[0]; qq.y = p.quat[1]; qq.z = p.quat[2]; qq.w = p.quat[3];
    HookMath::Transform m; HookMath::ToMatrix(&qq, &m);
    m.M41 = p.pos[0]; m.M42 = p.pos[1]; m.M43 = p.pos[2]; m.M44 = 1.0f;
    engine::ship::Drive(g.ent, m, true);
    ++s_writes;
    memcpy(g.lastW, p.pos, sizeof(g.lastW)); g.haveW = true; g.lastWUs = nowUs;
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
        Drive(g, nowUs);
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
        void* ghost = nullptr;
        for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) if (g_g[peer].used && g_g[peer].ent) ghost = g_g[peer].ent;
        LOGI("[Stats] peership tx=%u rx=%u ghost=%p asks=%u askFail=%u builds=%u removes=%u lost=%u writes=%u ext=%u | jitter frames=%u over15=%u (%.2f%%) pops=%u | self frames=%u over15=%u (%.2f%%)\n",
             s_tx, s_rx, ghost, s_asks, s_askFail, s_builds, s_removes, s_lost, s_writes, s_ext, s_frames, s_over,
             s_frames ? 100.0 * s_over / s_frames : 0.0, s_pops, s_selfFrames, s_selfOver,
             s_selfFrames ? 100.0 * s_selfOver / s_selfFrames : 0.0);
    }
}

}  // namespace

void Init() {
    if (!Cfg().peerShip) return;
    if (!Cfg().aiShips || !Cfg().shipReplay) { LOGE("[PeerShip] needs AiShips=1 and ShipReplay=1 (engine/spawnlib) - off\n"); return; }
    net::OnRecordKind(wire::kPeerShip, &OnRec);
    tick::Register("peership", 245, &Tick);
    LOGI("[PeerShip] on (PeerShipDelayMs %d)\n", Cfg().peerShipDelayMs);
}

}  // namespace v2::peership

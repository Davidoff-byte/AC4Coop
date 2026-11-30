// sync/ships (ships.h).
#include "ships.h"
#include "avatar.h"
#include "kinds.h"
#include "../core/config.h"
#include "../core/interp.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/ship.h"
#include "../engine/spawnkey.h"
#include "../engine/spawnlib.h"
#include "../engine/world.h"
#include "../net/net.h"
#include "../net/registry.h"

#include <atomic>
#include <cmath>
#include <cstring>

namespace v2::ships {
namespace {

constexpr int      kMax = 96;
constexpr uint64_t kStreamUs = 50000, kBindUs = 250000, kStatsUs = 5000000, kTrackUs = 500000;
constexpr uint64_t kUnseenUs = 10000000, kRxGoneUs = 10000000;
constexpr float    kBindM = 3000.0f, kNearM = 1000.0f;
constexpr uint8_t  kRecLen = 1 + 12 + 16;
constexpr int64_t  kExtrapUs = 150000;

float Planar2(const float a[3], const float b[3]) { const float dx = a[0] - b[0], dy = a[1] - b[1]; return dx * dx + dy * dy; }

// ---- host ------------------------------------------------------------------------------------------------------------
struct HostShip { bool used; void* ent; uint32_t netId; uint8_t cls; uint64_t lastSeenUs; };
HostShip g_host[kMax];
uint32_t g_counter = 0, h_sent = 0, h_removed = 0, h_full = 0;
int      h_tracked = 0;

bool NearAnyPlayer(const float p[3], float r) {
    float me[3];
    if (avatar::LocalPos(me) && Planar2(p, me) <= r * r) return true;
    for (uint8_t q = 1; q < net::kMaxPeers; ++q) { float pp[3]; if (net::PeerLive(q) && avatar::PeerPos(q, pp) && Planar2(p, pp) <= r * r) return true; }
    return false;
}

void Encode(const engine::ship::Hull& h, net::Record& r) {
    net::Writer w(r.data, sizeof(r.data));
    w.U8(h.cls); for (float f : h.pos) w.F32(f); for (float f : h.quat) w.F32(f);
    r.kind = wire::kShip; r.mask = 0; r.len = (uint8_t)w.size();
}

engine::ship::Hull g_list[kMax];

void HostTick(uint64_t nowUs) {
    const int n = engine::ship::List(g_list, kMax);
    void* mine = engine::ship::PlayerShip();
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    size_t off = net::BeginState(w, net::HostNowUs());
    uint8_t cnt = 0; h_tracked = 0;
    for (int i = 0; i < n; ++i) {
        const engine::ship::Hull& s = g_list[i];
        if (s.ent == mine || s.cls == engine::ship::kJackdaw || !s.cls || !NearAnyPlayer(s.pos, (float)Cfg().shipSyncRadiusM)) continue;
        HostShip* h = nullptr;
        for (HostShip& x : g_host) if (x.used && x.ent == s.ent) { h = &x; break; }
        if (!h) {
            for (HostShip& x : g_host) if (!x.used) { h = &x; break; }
            if (!h) { ++h_full; continue; }
            *h = HostShip{ true, s.ent, net::MakeNetId(0, 0x800000u | (++g_counter & 0x7FFFFFu)), s.cls, nowUs };
        }
        h->lastSeenUs = nowUs; h->cls = s.cls; ++h_tracked;
        net::Record r; r.netId = h->netId; Encode(s, r);
        if (!net::AddRecord(w, r)) {
            net::EndCount(w, off, cnt); net::SendState(body, w.size());
            w = net::Writer(body, sizeof(body)); off = net::BeginState(w, net::HostNowUs()); cnt = 0;
            net::AddRecord(w, r);
        }
        ++cnt; ++h_sent;
    }
    if (cnt) { net::EndCount(w, off, cnt); net::SendState(body, w.size()); }
    for (HostShip& h : g_host) {
        if (!h.used || nowUs - h.lastSeenUs < kUnseenUs) continue;
        net::Event e; e.type = wire::kShipGone; e.netId = h.netId; e.len = 0;
        net::PostEvent(net::kAllPeers, e);
        h.used = false; ++h_removed;
    }
}

// ---- guest -----------------------------------------------------------------------------------------------------------
struct Bound {
    bool used = false;
    uint32_t netId = 0;
    uint8_t cls = 0;
    interp::Buffer buf;
    float last[3] = {};
    uint64_t lastRxUs = 0;
    void* ent = nullptr; uint32_t gen = 0;
    void* comp = nullptr; bool saved = false, driveOff = false;
    float p0[3] = {}, p1[3] = {}; uint64_t t0 = 0, t1 = 0; int hist = 0;   // jitter: the last two actual positions
    void* res = nullptr; uint32_t resGen = 0;   // ShipReplay: the hull our spawner built for this record (bound to no other)
};
Bound g_b[kMax];
uint32_t g_gen = 0;
uint32_t g_rx = 0, g_binds = 0, g_unbinds = 0, g_noClass = 0, g_writes = 0, g_ext = 0, g_driveOff = 0, g_noDrive = 0;
uint32_t g_accFrames = 0, g_accJit = 0, g_pops = 0, g_frames = 0;
std::atomic<int> g_declineOn{0};

Bound* ById(uint32_t id) { for (Bound& b : g_b) if (b.used && b.netId == id) return &b; return nullptr; }

void Unbind(Bound& b) {
    if (b.ent && b.driveOff && b.gen == tick::WorldGen()) engine::ship::DriveRestore(b.ent, b.comp, b.saved);
    if (b.ent) ++g_unbinds;
    b.ent = nullptr; b.comp = nullptr; b.driveOff = false; b.hist = 0;
}

void OnShip(const net::InRecord& r) {
    if (net::IsHost() || r.rec.kind != wire::kShip || r.rec.len != kRecLen) return;
    net::Reader rd(r.rec.data, r.rec.len);
    const uint8_t cls = rd.U8(); interp::Pose p;
    for (float& f : p.pos) f = rd.F32();
    for (float& f : p.quat) f = rd.F32();
    if (!rd.ok()) return;
    Bound* b = ById(r.rec.netId);
    if (!b) {
        for (Bound& x : g_b) if (!x.used) { b = &x; break; }
        if (!b) return;
        *b = Bound{}; b->used = true; b->netId = r.rec.netId;
    }
    b->cls = cls; memcpy(b->last, p.pos, sizeof(b->last)); b->lastRxUs = net::HostNowUs();
    b->buf.Push((int64_t)r.stampUs, p);
    ++g_rx;
}

void OnGone(const net::InEvent& e) {
    if (Bound* b = ById(e.ev.netId)) { Unbind(*b); b->used = false; }
}

uint32_t g_resGot = 0, g_resGiven = 0, g_resOrphan = 0, g_resBound = 0, g_resLost = 0, g_wantsAsked = 0;

// ShipReplay: our spawner's finished builds become reservations (v1 ShipSpawnReplayFrame step 2: the record asked for it
// if the class matches, else a pending record of the class built, else a free hull).
void TakeBuilt() {
    uint32_t tag = 0, cls = 0; void* ent = nullptr;
    while (engine::spawnlib::TakeBuiltShip(&tag, &cls, &ent)) {
        ++g_resGot;
        Bound* to = ById(tag);
        if (!to || to->ent || to->res || to->cls != cls) {
            to = nullptr;
            for (Bound& x : g_b) if (x.used && !x.ent && !x.res && x.cls == cls) { to = &x; break; }
            if (to) ++g_resGiven;
        }
        if (!to) { ++g_resOrphan; LOGI("[Ship] replay hull %p class %u for %08X: no record of that class wants it\n", ent, cls, tag); continue; }
        to->res = ent; to->resGen = tick::WorldGen();
    }
}

bool IsResOther(void* ent, const Bound* self) {
    for (const Bound& o : g_b) if (&o != self && o.used && o.res == ent) return true;
    return false;
}

void Bind() {
    void* mine = engine::ship::PlayerShip();
    const int n = engine::ship::List(g_list, kMax);
    if (Cfg().shipReplay) TakeBuilt();
    for (Bound& b : g_b) {
        if (!b.used || b.ent || net::HostNowUs() - b.lastRxUs > 1000000) continue;
        if (!b.cls) { ++g_noClass; continue; }
        int best = -1; float bestD = kBindM * kBindM;
        if (b.res) {   // the hull built for this record, wherever it spawned
            for (int i = 0; i < n && b.resGen == tick::WorldGen(); ++i) if (g_list[i].ent == b.res) { best = i; bestD = Planar2(g_list[i].pos, b.last); break; }
            if (best < 0) {   // not (yet) on the naval list: kept while it is still a ship of this world
                if (b.resGen != tick::WorldGen() || !engine::ship::IsShip(b.res)) { b.res = nullptr; ++g_resLost; }
                continue;
            }
            ++g_resBound;
        }
        if (best < 0) for (int i = 0; i < n; ++i) {   // no reservation: the nearest free hull of the class
            const engine::ship::Hull& h = g_list[i];
            if (h.ent == mine || h.cls != b.cls || h.cls == engine::ship::kJackdaw || IsResOther(h.ent, &b)) continue;
            bool taken = false;
            for (const Bound& o : g_b) if (o.used && o.ent == h.ent) { taken = true; break; }
            if (taken) continue;
            const float d = Planar2(h.pos, b.last);
            if (d < bestD) { bestD = d; best = i; }
        }
        if (best < 0) {
            if (Cfg().shipReplay && engine::spawnlib::WantShip(b.cls, b.netId)) ++g_wantsAsked;
            continue;
        }
        b.res = nullptr;
        b.ent = g_list[best].ent; b.gen = tick::WorldGen(); b.hist = 0; ++g_binds;
        b.driveOff = engine::ship::DriveOff(b.ent, &b.comp, &b.saved);
        if (b.driveOff) ++g_driveOff; else ++g_noDrive;
        static uint32_t s_lines = 0;
        if (s_lines++ < 200) LOGI("[Ship] bind %08X class %u -> hull %p at %.0f m from its host ship, drive off %d host %llu us\n", b.netId,
                                  (unsigned)b.cls, b.ent, sqrtf(bestD), b.driveOff ? 1 : 0, (unsigned long long)net::HostNowUs());
    }
}

void Drive(uint64_t nowUs) {
    const int64_t T = (int64_t)net::HostNowUs() - (int64_t)Cfg().aiShipDelayMs * 1000;
    for (Bound& b : g_b) {
        if (!b.used || !b.ent) continue;
        if (!engine::ship::IsShip(b.ent) || b.gen != tick::WorldGen()) { b.ent = nullptr; b.driveOff = false; ++g_unbinds; continue; }   // freed: no restore
        // jitter on what the hull actually did since the last write (v1 [ShipSmooth]: frames over 15 m/s^2, steps over 1 m)
        float a[3], q[4];
        if (engine::ship::Pose(b.ent, a, q)) {
            if (b.hist >= 2 && nowUs > b.t1 && b.t1 > b.t0) {
                const float dt1 = (float)(nowUs - b.t1) / 1e6f, dt0 = (float)(b.t1 - b.t0) / 1e6f;
                float acc2 = 0;
                for (int k = 0; k < 3; ++k) { const float v1 = (a[k] - b.p1[k]) / dt1, v0 = (b.p1[k] - b.p0[k]) / dt0; const float ak = (v1 - v0) / ((dt1 + dt0) * 0.5f); acc2 += ak * ak; }
                ++g_accFrames; if (acc2 > 225.0f) ++g_accJit;
                const float step2 = (a[0] - b.p1[0]) * (a[0] - b.p1[0]) + (a[1] - b.p1[1]) * (a[1] - b.p1[1]) + (a[2] - b.p1[2]) * (a[2] - b.p1[2]);
                if (step2 > 1.0f) ++g_pops;
            }
            memcpy(b.p0, b.p1, sizeof(b.p0)); b.t0 = b.t1; memcpy(b.p1, a, sizeof(b.p1)); b.t1 = nowUs; if (b.hist < 2) ++b.hist;
        }
        interp::Pose p;
        const interp::How how = b.buf.Sample(T, kExtrapUs, p);
        if (how == interp::How::Empty) continue;
        if (how == interp::How::Extrap) ++g_ext;
        HookMath::Quaternion qq; qq.x = p.quat[0]; qq.y = p.quat[1]; qq.z = p.quat[2]; qq.w = p.quat[3];
        HookMath::Transform m; HookMath::ToMatrix(&qq, &m);
        m.M41 = p.pos[0]; m.M42 = p.pos[1]; m.M43 = p.pos[2]; m.M44 = 1.0f;
        engine::ship::Drive(b.ent, m, true);
        ++g_writes;
    }
    ++g_frames;
}

void Expire() {
    for (Bound& b : g_b) if (b.used && net::HostNowUs() - b.lastRxUs > kRxGoneUs) { Unbind(b); b.used = false; }
}

// ---- measures --------------------------------------------------------------------------------------------------------
uint64_t g_lastStatsUs = 0, g_lastTrackUs = 0, g_firstGuestUs = 0;
uint32_t s_trackLines = 0;

void Track(uint64_t nowUs) {
    if (nowUs - g_lastTrackUs < kTrackUs || s_trackLines >= 20000) return;
    g_lastTrackUs = nowUs;
    float me[3];
    if (!avatar::LocalPos(me)) return;
    const uint64_t host = net::HostNowUs();
    struct C { uint32_t id; void* ent; float d; };
    C c[kMax]; int nc = 0;
    if (net::IsHost()) { for (const HostShip& h : g_host) if (h.used) { float p[3], q[4]; if (engine::ship::Pose(h.ent, p, q)) c[nc++] = C{ h.netId, h.ent, Planar2(p, me) }; } }
    else for (const Bound& b : g_b) if (b.used && b.ent) { float p[3], q[4]; if (engine::ship::Pose(b.ent, p, q)) c[nc++] = C{ b.netId, b.ent, Planar2(p, me) }; }
    for (int i = 1; i < nc; ++i) { const C x = c[i]; int j = i - 1; while (j >= 0 && c[j].d > x.d) { c[j + 1] = c[j]; --j; } c[j + 1] = x; }
    for (int i = 0; i < nc && i < 8; ++i) {
        float p[3], q[4];
        if (!engine::ship::Pose(c[i].ent, p, q)) continue;
        ++s_trackLines;
        LOGI("[Ship] track %08X %s pos %.2f %.2f %.2f dist %.0f host %llu us\n", c[i].id, net::IsHost() ? "host" : "bound", p[0], p[1], p[2],
             sqrtf(c[i].d), (unsigned long long)host);
    }
}

void Stats(uint64_t nowUs) {
    if (nowUs - g_lastStatsUs < kStatsUs) return;
    g_lastStatsUs = nowUs;
    if (net::IsHost()) {
        LOGI("[Stats] ships host tracked=%d sent=%u removed=%u full=%u\n", h_tracked, h_sent, h_removed, h_full);
        h_sent = 0;
        return;
    }
    float me[3]; const bool hm = avatar::LocalPos(me);
    int entries = 0, bound = 0, unbound1k = 0, bound1k = 0, guestOnly1k = 0, local1k = 0;
    for (const Bound& b : g_b) {
        if (!b.used) continue;
        ++entries; if (b.ent) ++bound;
        if (hm && Planar2(b.last, me) <= kNearM * kNearM) { if (b.ent) ++bound1k; else ++unbound1k; }
    }
    if (hm) {
        void* mine = engine::ship::PlayerShip();
        const int n = engine::ship::List(g_list, kMax);
        for (int i = 0; i < n; ++i) {
            const engine::ship::Hull& h = g_list[i];
            if (h.ent == mine || h.cls == engine::ship::kJackdaw || Planar2(h.pos, me) > kNearM * kNearM) continue;
            ++local1k;
            bool isBound = false;
            for (const Bound& b : g_b) if (b.used && b.ent == h.ent) { isBound = true; break; }
            if (!isBound) ++guestOnly1k;
        }
    }
    LOGI("[Stats] ships guest entries=%d bound=%d bound1k=%d unbound1k=%d local1k=%d guestOnly1k=%d rx=%u binds=%u unbinds=%u noClass=%u "
         "writes=%u ext=%u driveOff=%u noDrive=%u frames=%u | jitter accFrames=%u over15=%u (%.2f%%) pops=%u | declined=%u\n",
         entries, bound, bound1k, unbound1k, local1k, guestOnly1k, g_rx, g_binds, g_unbinds, g_noClass, g_writes, g_ext, g_driveOff, g_noDrive,
         g_frames, g_accFrames, g_accJit, g_accFrames ? 100.0 * g_accJit / g_accFrames : 0.0, g_pops, engine::spawnkey::NavalDeclined());
    g_rx = 0; g_noClass = 0;
    if (Cfg().shipReplay) {
        const engine::spawnlib::ShipStats s = engine::spawnlib::GetShips();
        LOGI("[Stats] shipreplay lib=%u libCls=%u wants=%u asked=%u noSpec=%u throttle=%u gaveUp=%u fired=%u submitFail=%u built=%u classMiss=%u "
             "timeouts=%u badSpec=%u unarmed=%u busy=%u (st1 %u st2 %u bad %u other %u) declSlot=%u | res got=%u given=%u orphan=%u bound=%u lost=%u | ownerSwap=%u miss=%u late=%u "
             "bw restored=%u decl=%u kept=%u early=%u | redir=%u fail=%u owned=%u | inf live=%u dead=%u reqDtor=%u | fo4=%u fo10=%u fo19=%u\n",
             s.lib, s.libCls, s.wants, g_wantsAsked, s.noSpec, s.throttle, s.gaveUp, s.fired, s.submitFail, s.built, s.classMiss, s.timeouts,
             s.badSpec, s.unarmed, s.busy, s.busy1, s.busy2, s.busyBad, s.busyOther, s.declSlot, g_resGot, g_resGiven, g_resOrphan, g_resBound, g_resLost, s.ownerSwap, s.ownerSwapMiss,
             s.lateRestore, s.bwRestored, s.bwRestoredDecl, s.bwKept, s.bwEarly, s.redir, s.redirFail, s.redirOwned, s.infLive, s.infDead, s.reqDtor,
             s.adopt4, s.adopt10, s.released19);
    }
}

uint64_t g_lastStreamUs = 0, g_lastBindUs = 0;

void Tick(void*, uint64_t nowUs) {
    const uint32_t gen = tick::WorldGen();
    if (gen != g_gen) { g_gen = gen; for (Bound& b : g_b) { b.ent = nullptr; b.res = nullptr; b.driveOff = false; b.buf.Clear(); } }   // a reload freed every hull
    if (Cfg().shipReplay && !net::IsHost()) engine::spawnlib::Tick(nowUs);   // once per frame (also ticked by sync/owned)
    // the guest declines its own naval spawns only while it is linked and in world (engine threads read this)
    g_declineOn.store(!net::IsHost() && !Cfg().guestShipTraffic && net::LivePeers() > 0 && tick::InWorld() ? 1 : 0, std::memory_order_release);
    if (net::LivePeers() == 0 || !engine::CurrentWorld()) return;
    if (net::IsHost()) {
        if (nowUs - g_lastStreamUs >= kStreamUs) { g_lastStreamUs = nowUs; HostTick(nowUs); }
    } else {
        if (nowUs - g_lastBindUs >= kBindUs) { g_lastBindUs = nowUs; Bind(); Expire(); }
        Drive(nowUs);
    }
    Track(nowUs);
    Stats(nowUs);
}

}  // namespace

void Init() {
    if (!Cfg().aiShips) return;
    net::OnRecordKind(wire::kShip, &OnShip);
    net::OnEventType(wire::kShipGone, &OnGone);
    if (!engine::spawnkey::Install()) LOGW("[Ship] spawn hooks refused: the guest cannot decline its own naval traffic\n");
    engine::spawnkey::SetNavalDecline(&g_declineOn);
    if (Cfg().shipReplay && !engine::spawnlib::Install()) LOGE("[Ship] spawnlib hooks refused: no ship replay\n");
    tick::Register("ships", 240, &Tick);
    LOGI("[Ship] on (AiShipDelayMs %d, ShipSyncRadiusM %d, GuestShipTraffic %d, ShipReplay %d)\n", Cfg().aiShipDelayMs, Cfg().shipSyncRadiusM,
         Cfg().guestShipTraffic, Cfg().shipReplay);
}

}  // namespace v2::ships

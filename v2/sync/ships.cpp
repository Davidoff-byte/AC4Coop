// sync/ships (ships.h).
#include "ships.h"
#include <cstdio>
#include "avatar.h"
#include "kinds.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/jit.h"
#include "../core/interp.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../core/crash_ctx.h"
#include "peership.h"
#include "shiphit.h"
#include "shipstate_wire.h"
#include "../sdk/naval.h"
#include "../sdk/spawn.h"
#include "../sdk/world.h"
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
constexpr uint8_t  kRecLenNaval = kRecLen + 4 + 4 + 1;   // [Coop] Naval: + hull f32 | max hull f32 | flags u8 (1 crippled)
constexpr uint8_t  kRecLenSail = kRecLenNaval + 1;      // [Coop] ShipSails: + sail state u8 (+0x314; 0xFF unknown)
constexpr int64_t  kExtrapUs = 150000;

float Planar2(const float a[3], const float b[3]) { const float dx = a[0] - b[0], dy = a[1] - b[1]; return dx * dx + dy * dy; }

// ---- [Coop] ShipLook: what each ship on this copy was built from (engine/spawnlib BuiltLook, every AI ship build) -------
constexpr int kLooks = 256;
struct LookE { void* ent; uint32_t gen; shipwire::Look look; uint16_t c8, c14; };
LookE    g_lookT[kLooks]; int g_lookNext = 0;
uint32_t g_lookPumped = 0;
void PumpLooks() {
    sdk::spawn::BuiltLook bl;
    while (sdk::spawn::TakeBuiltLook(&bl)) {
        ++g_lookPumped;
        LookE* e = nullptr;
        for (LookE& x : g_lookT) if (x.ent == bl.ent) { e = &x; break; }   // an address reused by a new build: the newest wins
        if (!e) { e = &g_lookT[g_lookNext]; g_lookNext = (g_lookNext + 1) % kLooks; }
        e->ent = bl.ent; e->gen = tick::WorldGen(); e->c8 = bl.c8; e->c14 = bl.c14;
        e->look = shipwire::Look{}; e->look.tplId = bl.tplId; e->look.selId = bl.selId;
        e->look.n = bl.n < 0 ? 0 : (bl.n > shipwire::kMaxKeys ? shipwire::kMaxKeys : bl.n);
        memcpy(e->look.keys, bl.keys, 4u * (size_t)e->look.n);
    }
}
const LookE* LookOf(void* ent) {
    if (!ent) return nullptr;
    for (const LookE& x : g_lookT) if (x.ent == ent && x.gen == tick::WorldGen()) return &x;
    return nullptr;
}
uint32_t LookHash(const shipwire::Look& l) {
    uint32_t h = 0x811C9DC5u;
    auto mix = [&](uint32_t v) { for (int b = 0; b < 4; ++b) { h ^= (v >> (8 * b)) & 0xFFu; h *= 0x01000193u; } };
    mix((uint32_t)l.tplId); mix((uint32_t)(l.tplId >> 32)); mix((uint32_t)l.selId); mix((uint32_t)(l.selId >> 32));
    for (int i = 0; i < l.n; ++i) mix(l.keys[i]);
    return h;
}
uint32_t DamageHash(const shipwire::Damage& d) {
    uint32_t h = d.sig ^ (uint32_t)d.n * 0x9E3779B1u;
    for (int i = 0; i < d.n; ++i) { h ^= d.stage[i]; h *= 0x01000193u; }
    return h;
}



// ---- host ------------------------------------------------------------------------------------------------------------
// Streaming has 300 m of hysteresis, and a ship leaving it is gone at once. Run 10: a ship past the radius stayed tracked
// (unseen timer 10 s) with no records, so its guest hull froze for ~9 s (17-18 pairs of up to 92 m per such ship).
constexpr float kHystM = 300.0f;
struct HostShip {
    bool used; void* ent; uint32_t netId; uint8_t cls; uint64_t lastSeenUs, lastSentUs; bool cycleSeen, cycleNear; Jit nat, natP;
    // [Coop] Naval (zero defaults: the table stays zero-initialized data)
    void* gcl = nullptr; uint64_t gclTryUs = 0; float hull = 0.0f, mx = 0.0f; int crip = 0; bool known = false;
    // [Coop] Boarding: a boarding of this ship on our copy (localBoard) or on a guest's (boardPeer = its id + 1)
    uint32_t st = 0; bool localBoard = false, overPending = false; uint64_t overUs = 0; uint8_t boardPeer = 0;
    uint64_t boardPeerDownUs = 0;   // review 2026-12-05 (S5): when the boarding guest's link went down (0 = up)
    uint64_t boardCancelUs = 0;     // a guest boarding cancelled here: no "host boards" until Boarded clears (or 30 s)
    bool sinking = false;   // [Coop] Naval: statechart Sinking or Sunk (sent with the hull)
    uint64_t lookSentUs = 0, dmgSentUs = 0, dmgCheckUs = 0; uint32_t dmgHash = 0;   // [Coop] ShipLook / ShipDamage (0 = send now)
};
// [Coop] ShipReentry, host: ships that left the radius but are still on the naval list keep their NetId here.
struct Remem { void* ent; uint32_t netId; uint8_t cls; uint32_t gen; bool seen; };
constexpr int kRemem = 96;
Remem    g_rem[kRemem] = {};
uint32_t h_reentries = 0, h_remGone = 0;
// A1 control (2026-11-30, after run 12): the same metric every frame on the host's own engine-driven ships it streams.
uint32_t h_natFrames = 0, h_natOver = 0, h_natPFrames = 0, h_natPOver = 0;   // P: the read paired with the previous tick's time
HostShip g_host[kMax];

uint32_t g_counter = 0, h_sent = 0, h_removed = 0, h_full = 0;
uint32_t h_lookSent = 0, h_lookUnknown = 0, h_dmgSent = 0, h_dmgChanges = 0, h_dmgReadFail = 0;   // [Coop] ShipLook / ShipDamage
constexpr uint64_t kLookEveryUs = 5000000, kDmgCheckUs = 250000, kDmgEveryUs = 1000000;
int      h_tracked = 0;

bool NearAnyPlayer(const float p[3], float r) {
    float me[3];
    if (avatar::LocalPos(me) && Planar2(p, me) <= r * r) return true;
    for (uint8_t q = 1; q < net::kMaxPeers; ++q) { float pp[3]; if (net::PeerLive(q) && avatar::PeerPos(q, pp) && Planar2(p, pp) <= r * r) return true; }
    return false;
}

void Encode(const sdk::naval::ship::Hull& h, const HostShip* hs, net::Record& r) {
    net::Writer w(r.data, sizeof(r.data));
    w.U8(h.cls); for (float f : h.pos) w.F32(f); for (float f : h.quat) w.F32(f);
    if (hs) {
        w.F32(hs->hull); w.F32(hs->mx); w.U8((uint8_t)((hs->crip > 0 ? 1 : 0) | (hs->sinking ? 2 : 0)));
        if (Cfg().shipSails) { sdk::naval::ship::Requested q{}; w.U8(sdk::naval::ship::GetRequested(h.ent, &q) ? (uint8_t)q.sail : (uint8_t)0xFF); }
    }
    r.kind = wire::kShip; r.mask = 0; r.len = (uint8_t)w.size();
}

// [Coop] Naval, host: the streamed ship's hull, max and cripple flag (its GcLShip, looked up at most once a second)
void HostHull(HostShip& h, uint64_t nowUs) {
    float hp = -1.0f, mx = -1.0f; int c = -1;
    if (!sdk::naval::pvp::ShipHull(h.gcl, h.ent, &hp, &mx, &c)) {
        h.gcl = nullptr;
        if (nowUs - h.gclTryUs < 1000000) return;
        h.gclTryUs = nowUs; h.gcl = sdk::naval::ship::Logic(h.ent);
        if (!sdk::naval::pvp::ShipHull(h.gcl, h.ent, &hp, &mx, &c)) return;
    }
    if (h.known && c != h.crip)
        LOGI("[Naval] host ship %08X crippled %d -> %d hull %.1f/%.1f host %llu us\n", h.netId, h.crip, c, hp, mx, (unsigned long long)net::HostNowUs());
    if (h.known && hp <= 0.0f && h.hull > 0.0f)
        LOGI("[Naval] host ship %08X hull %.1f -> %.1f (sinking) host %llu us\n", h.netId, h.hull, hp, (unsigned long long)net::HostNowUs());
    h.hull = hp; h.mx = mx; h.crip = c; h.known = true;
    h.sinking = (sdk::naval::rules::States(h.gcl, h.ent) & (sdk::naval::rules::kSinking | sdk::naval::rules::kSunk)) != 0 || hp <= 0.0f;
}

sdk::naval::ship::Hull g_list[kMax];

void HostTick(uint64_t nowUs) {
    const int n = sdk::naval::ship::List(g_list, kMax);
    void* mine = sdk::naval::ship::PlayerShip();
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const uint64_t stamp = net::HostAtLocal(nowUs);
    size_t off = net::BeginState(w, stamp);
    uint8_t cnt = 0; h_tracked = 0;
    const float R = (float)Cfg().shipSyncRadiusM;
    for (HostShip& x : g_host) { x.cycleSeen = false; x.cycleNear = false; }
    for (Remem& m : g_rem) m.seen = false;
    auto add = [&](const net::Record& r) {
        if (!net::AddRecord(w, r)) {
            net::EndCount(w, off, cnt); net::SendState(body, w.size());
            w = net::Writer(body, sizeof(body)); off = net::BeginState(w, stamp); cnt = 0;
            net::AddRecord(w, r);
        }
        ++cnt;
    };
    for (int i = 0; i < n; ++i) {
        const sdk::naval::ship::Hull& s = g_list[i];
        if (s.ent == mine || s.cls == sdk::naval::ship::kJackdaw || !s.cls) continue;
        if (Cfg().shipReentry) for (Remem& m : g_rem) if (m.ent == s.ent) m.seen = true;
        HostShip* h = nullptr;
        for (HostShip& x : g_host) if (x.used && x.ent == s.ent) { h = &x; break; }
        if (h) { h->cycleSeen = true; h->lastSeenUs = nowUs; }
        if (!NearAnyPlayer(s.pos, h ? R + kHystM : R)) continue;
        if (!h) {
            for (HostShip& x : g_host) if (!x.used) { h = &x; break; }
            if (!h) { ++h_full; continue; }
            uint32_t id = 0;
            if (Cfg().shipReentry) for (Remem& m : g_rem) if (m.ent == s.ent && m.cls == s.cls && m.gen == tick::WorldGen()) {
                id = m.netId; m.ent = nullptr; ++h_reentries;
                LOGI("[Ship] reentry host %08X class %u back in the radius host %llu us\n", id, (unsigned)s.cls, (unsigned long long)net::HostNowUs());
                break;
            }
            if (!id) id = net::MakeNetId(0, 0x800000u | (++g_counter & 0x7FFFFFu));
            *h = HostShip{ true, s.ent, id, s.cls, nowUs, 0, true, false, Jit{}, Jit{} };
            if (Cfg().naval) sdk::naval::pvp::SetAi((int)(h - g_host), h->ent, h->netId);
        }
        h->cycleNear = true; h->lastSentUs = nowUs; h->cls = s.cls; ++h_tracked;
        if (Cfg().naval) HostHull(*h, nowUs);
        net::Record r; r.netId = h->netId; Encode(s, Cfg().naval && h->known && h->mx > 0.0f ? h : nullptr, r);
        add(r); ++h_sent;
        if (Cfg().shipLook && (!h->lookSentUs || nowUs - h->lookSentUs >= kLookEveryUs)) {   // on (re)track, then every 5 s
            if (const LookE* le = LookOf(h->ent)) {
                net::Record lr; lr.netId = h->netId;
                if (shipwire::EncodeLook(le->look, lr)) { add(lr); ++h_lookSent; h->lookSentUs = nowUs; }
            } else { ++h_lookUnknown; h->lookSentUs = nowUs; }
        }
        if (Cfg().shipDamage && (!h->dmgCheckUs || nowUs - h->dmgCheckUs >= kDmgCheckUs)) {   // read 4 Hz; send on change + 1 Hz
            h->dmgCheckUs = nowUs;
            static shipwire::Damage s_d;
            if (sdk::naval::state::Read(h->ent, &s_d)) {
                const uint32_t dh = DamageHash(s_d);
                if (dh != h->dmgHash || !h->dmgSentUs || nowUs - h->dmgSentUs >= kDmgEveryUs) {
                    if (dh != h->dmgHash && h->dmgSentUs) {
                        ++h_dmgChanges;
                        static uint32_t s_dl = 0;
                        if (s_dl++ < 400) LOGI("[ShipDamage] host %08X stages changed: n %d sig %08X hash %08X -> %08X host %llu us\n", h->netId, s_d.n, s_d.sig,
                                               h->dmgHash, dh, (unsigned long long)net::HostNowUs());
                    }
                    net::Record dr; dr.netId = h->netId;
                    if (shipwire::EncodeDamage(s_d, dr)) { add(dr); ++h_dmgSent; h->dmgSentUs = nowUs; h->dmgHash = dh; }
                }
            } else ++h_dmgReadFail;
        }
    }
    if (cnt) { net::EndCount(w, off, cnt); net::SendState(body, w.size()); }
    for (HostShip& h : g_host) {
        if (!h.used) continue;
        const bool outOfRange = h.cycleSeen && !h.cycleNear;   // on the list, past the radius + hysteresis: gone now
        if (!outOfRange && nowUs - h.lastSeenUs < kUnseenUs) continue;
        if (h.localBoard) {   // [Coop] Boarding: our boarding of it ended with the ship gone (its request released)
            net::Event be; be.type = wire::kBoard; be.netId = h.netId; be.len = 2; be.data[0] = 2; be.data[1] = 1;
            net::PostEvent(net::kAllPeers, be);
            LOGI("[Board] host boarding of %08X over: ship gone (outcome 1) host %llu us\n", h.netId, (unsigned long long)net::HostNowUs());
            h.localBoard = false;
        }
        net::Event e; e.type = wire::kShipGone; e.netId = h.netId; e.len = 0;
        if (Cfg().shipReentry && outOfRange && sdk::naval::ship::IsShip(h.ent)) {   // still sails here: keep its NetId
            Remem* m = nullptr;
            for (Remem& x : g_rem) if (!x.ent) { m = &x; break; }
            if (m) { *m = Remem{ h.ent, h.netId, h.cls, tick::WorldGen(), true }; e.len = 1; e.data[0] = shipwire::kGoneRange; }
        }
        net::PostEvent(net::kAllPeers, e);
        sdk::naval::pvp::SetAi((int)(&h - g_host), nullptr, 0);
        h.used = false; ++h_removed;
    }
    if (Cfg().shipReentry) for (Remem& m : g_rem) {   // a remembered ship gone from the naval list (or another World): gone now
        if (!m.ent || (m.seen && m.gen == tick::WorldGen())) continue;
        net::Event e; e.type = wire::kShipGone; e.netId = m.netId; e.len = 0;
        net::PostEvent(net::kAllPeers, e);
        m.ent = nullptr; ++h_remGone;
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
    uint64_t resUs = 0;                         // when it was built (clock::NowUs)
    bool ours = false;                          // the bound hull is one our spawner built (removed with its record)
    Jit wj; float lastW[3] = {}; bool haveW = false;   // A1 diagnostics: the written curve, and the last write
    uint64_t lastWUs = 0; Jit aj, oj;                  // A1: reads paired with their write's time (aj), and the old pairing (oj)
    // [Coop] Naval: the host's hull for this ship and our hull's GcLShip (the mirror goes through its own setter)
    // (zero defaults: g_b stays zero-initialized data; hostMax > 0 = the host's hull is known)
    void* gcl = nullptr; float hostHull = 0.0f, hostMax = 0.0f; int hostCrip = 0, localCrip = 0; bool localKnown = false;
    float lastTried = 0.0f; bool tried = false;
    int hostSail = -1; uint32_t sailComp = 0;    // [Coop] ShipSails: the host's sail state; our component registered for it
    bool hostSink = false, sinkPosted = false;   // the host's ship is sinking: ours gets the engine's sink event, once
    uint64_t gclTryUs = 0;                       // the last GcLShip lookup (retried once a second while it is null)
    // [Coop] Boarding: we board this hull on our copy (boarding: no drive, no mirror, its hits local until the outcome)
    uint32_t st = 0; bool boarding = false, overPending = false; uint64_t overUs = 0;
    // [Coop] ShipLook / ShipDamage / ShipCripple / ShipReentry
    bool haveLook = false, pairLogged = false; shipwire::Look look;
    bool haveDmg = false; shipwire::Damage dmg; uint64_t dmgApplyUs = 0; int dmgLast = -3;
    bool cripPosted = false;
    bool parked = false; uint64_t parkUs = 0;
};
Bound g_b[kMax];
uint32_t g_lookPairs = 0, g_lookEq = 0, g_lookNe = 0, g_lookLocalUnknown = 0, g_lookSkip = 0, g_lookRx = 0;
uint32_t g_dmgRx = 0, g_dmgEq = 0, g_dmgSet = 0, g_dmgStages = 0, g_dmgMis = 0, g_dmgFail = 0, g_dmgNe = 0;
uint32_t g_cripPosts = 0, g_cripFail = 0, g_parks = 0, g_reentries = 0, g_parkExpired = 0;
uint32_t g_navMirrors = 0, g_navMirrorFail = 0, g_navMaxSets = 0, g_navMaxFail = 0;
uint32_t g_gen = 0;
uint32_t g_rx = 0, g_binds = 0, g_unbinds = 0, g_noClass = 0, g_writes = 0, g_ext = 0, g_driveOff = 0, g_noDrive = 0;
uint32_t g_accFrames = 0, g_accJit = 0, g_pops = 0, g_frames = 0;
uint32_t g_oldFrames = 0, g_oldOver = 0, g_wFrames = 0, g_wOver = 0, g_res1 = 0, g_res5 = 0, g_res20 = 0, g_resN = 0; double g_resSum = 0;   // A1 diagnostics
std::atomic<int> g_declineOn{0};

Bound* ById(uint32_t id) { for (Bound& b : g_b) if (b.used && b.netId == id) return &b; return nullptr; }

uint32_t g_removed = 0, g_engineRemoved = 0;   // engineRemoved: [Coop] RemoveOnce, bound hulls whose removal the engine queued
uint32_t g_resGot = 0, g_resGiven = 0, g_resOrphan = 0, g_resBound = 0, g_resLost = 0, g_wantsAsked = 0;
void AddOrphan(void* ent, uint32_t gen, uint64_t tUs);   // below: a built hull no record holds, removed once settled

// A hull our spawner built leaves with its record (the engine's own ship removal, engine/ship Remove): it is no ship of
// the guest's own traffic, and left alone it would sail on as a guest-only ship (A3). Others get their drive back.
void Unbind(Bound& b) {
    if (b.ent && b.gen == tick::WorldGen() && !sdk::naval::ship::RemoveRequested(b.ent)) {   // RemoveOnce: not again
        if (b.ours) { sdk::naval::rules::RemoveHull(b.ent, Cfg().shipRemoveByRequest != 0, "replay (record gone)", clock::NowUs()); ++g_removed; }
        else if (b.driveOff) sdk::naval::ship::DriveRestore(b.ent, b.comp, b.saved);
    }
    if (b.ent) ++g_unbinds;
    // A hull built for this record but never bound (its record went first) is ours alone: without this it sailed on as a
    // guest-only ship (A3). It leaves like any other orphan (same world only; RemoveOnce).
    if (b.res && b.res != b.ent && b.resGen == tick::WorldGen() && !sdk::naval::ship::RemoveRequested(b.res)) {   // read before Untrack clears it
        ++g_resOrphan; AddOrphan(b.res, b.resGen, b.resUs); }
    sdk::naval::ship::Untrack(b.ent); sdk::naval::ship::Untrack(b.res);
    b.res = nullptr;
    sdk::naval::ship::ClearSail(b.sailComp); b.sailComp = 0;
    sdk::naval::pvp::SetReplica((int)(&b - g_b), nullptr, nullptr, 0);
    b.ent = nullptr; b.comp = nullptr; b.driveOff = false; b.hist = 0; b.ours = false; b.wj = Jit{}; b.aj = Jit{}; b.oj = Jit{}; b.haveW = false; b.lastWUs = 0;
    b.gcl = nullptr; b.localKnown = false; b.tried = false; b.sinkPosted = false;
    b.parked = false; b.pairLogged = false; b.cripPosted = false; b.dmgApplyUs = 0; b.dmgLast = -3;
}

void OnShip(const net::InRecord& r) {
    if (net::IsHost() || r.peer != 0 || r.rec.kind != wire::kShip || (r.rec.len != kRecLen && r.rec.len != kRecLenNaval && r.rec.len != kRecLenSail)) return;
    net::Reader rd(r.rec.data, r.rec.len);
    const uint8_t cls = rd.U8(); interp::Pose p;
    for (float& f : p.pos) f = rd.F32();
    for (float& f : p.quat) f = rd.F32();
    float hull = -1.0f, mx = -1.0f; int crip = -1;
    bool sink = false;
    int sail = -1;
    if (r.rec.len >= kRecLenNaval) { hull = rd.F32(); mx = rd.F32(); const uint8_t f = rd.U8(); crip = f & 1; sink = (f & 2) != 0; }
    if (r.rec.len == kRecLenSail) { const uint8_t s = rd.U8(); sail = s <= 3 ? s : -1; }
    if (!rd.ok()) return;
    Bound* b = ById(r.rec.netId);
    if (!b) {
        for (Bound& x : g_b) if (!x.used) { b = &x; break; }
        if (!b) return;
        *b = Bound{}; b->used = true; b->netId = r.rec.netId;
    }
    if (b->parked) {   // [Coop] ShipReentry: the same ship back in the radius; its parked hull is driven again
        b->parked = false; b->buf.Clear(); b->hist = 0; b->haveW = false; b->dmgApplyUs = 0; ++g_reentries;
        LOGI("[Ship] reentry %08X: hull %p kept %.1f s, driven again host %llu us\n", b->netId, b->ent,
             (double)(clock::NowUs() - b->parkUs) / 1e6, (unsigned long long)net::HostNowUs());
    }
    b->cls = cls; memcpy(b->last, p.pos, sizeof(b->last)); b->lastRxUs = net::HostNowUs();
    if (mx > 0.0f) { b->hostHull = hull; b->hostMax = mx; b->hostCrip = crip; b->hostSink = sink; }
    if (r.rec.len == kRecLenSail) b->hostSail = sail;
    b->buf.Push((int64_t)r.stampUs, p);
    ++g_rx;
}

void OnGone(const net::InEvent& e) {
    if (net::IsHost() || e.peer != 0) return; // review 2026-12-05 (F1): host authority; a relayed record carries its origin guest, never 0
    Bound* b = ById(e.ev.netId);
    if (!b) return;
    if (Cfg().shipReentry && e.ev.len >= 1 && e.ev.data[0] == shipwire::kGoneRange && b->ent && !b->boarding) {
        b->parked = true; b->parkUs = clock::NowUs(); ++g_parks;   // [Coop] ShipReentry: keep the hull for this NetId
        LOGI("[Ship] park %08X: hull %p kept up to %d s host %llu us\n", b->netId, b->ent, Cfg().shipReentryParkSec, (unsigned long long)net::HostNowUs());
        return;
    }
    Unbind(*b); b->used = false;
}

void OnLook(const net::InRecord& r) {   // [Coop] ShipLook
    if (net::IsHost() || r.peer != 0 || !Cfg().shipLook) return;
    shipwire::Look l;
    if (!shipwire::DecodeLook(r.rec, l)) return;
    Bound* b = ById(r.rec.netId);
    if (!b) return;
    ++g_lookRx;
    if (!b->haveLook || !shipwire::LookEqual(b->look, l)) b->pairLogged = false;
    b->look = l; b->haveLook = true;
}

void OnDamage(const net::InRecord& r) {   // [Coop] ShipDamage
    if (net::IsHost() || r.peer != 0 || !Cfg().shipDamage) return;
    Bound* b = ById(r.rec.netId);
    if (!b) return;
    if (!shipwire::DecodeDamage(r.rec, b->dmg)) { b->haveDmg = false; return; }
    b->haveDmg = true; b->dmgApplyUs = 0; ++g_dmgRx;
}

uint32_t g_sailEq = 0, g_sailNe = 0, g_sailNoComp = 0;   // [Coop] ShipSails: per bound hull and drive tick

// Runs 9 and 11 (2026-11-30): the guest crashed 0.5 s after binding a replay hull 0.15-0.19 s after its build (write
// fault 0x0134E162: a graph handler, sub_134E130, writing the ActionComponent of an entity that has none; our hull was in
// the faulting frame's locals both times). Run 10 bound its first one 11 s after the build: 9 builds, no crash. v1 placed
// its spawns 1.5 s after the build (spawn_lib.cpp kPlaceDelayMs). A replay hull is driven, or removed, only once settled.
// UNVERIFIED that the early drive is the cause.
// 0 since 2026-11-30 (after run 16): run 15 crashed with no drive at all, so the early-drive hypothesis is refuted, and the
// settle only left fresh hulls standing at their spawn points (run 16 A3: a class-miss hull at 992 m during its 2 s).
constexpr uint64_t kSettleUs = 0;
constexpr int kOrphans = 16;
struct Orphan { void* ent; uint32_t gen; uint64_t tUs; };
Orphan g_orphan[kOrphans]; int g_orphanN = 0;
uint32_t g_orphanFull = 0;   // orphans removed at once because the list was full (they were dropped, and sailed on, before)
void AddOrphan(void* ent, uint32_t gen, uint64_t tUs) {
    if (g_orphanN < kOrphans) { g_orphan[g_orphanN++] = Orphan{ ent, gen, tUs }; return; }
    if (++g_orphanFull <= 20) LOGW("[Ship] orphan list full (%d): replay hull %p removed now (%u so far)\n", kOrphans, ent, g_orphanFull);
    if (gen == tick::WorldGen()) { sdk::naval::rules::RemoveHull(ent, Cfg().shipRemoveByRequest != 0, "replay orphan (list full)", clock::NowUs()); ++g_removed; }
}
uint32_t g_settleWaits = 0;
void RemoveSettledOrphans() {
    const uint64_t now = clock::NowUs();
    for (int i = 0; i < g_orphanN; ) {
        Orphan& o = g_orphan[i];
        if (now - o.tUs < kSettleUs) { ++i; continue; }
        if (o.gen == tick::WorldGen()) { sdk::naval::rules::RemoveHull(o.ent, Cfg().shipRemoveByRequest != 0, "replay orphan", now); ++g_removed; }
        g_orphan[i] = g_orphan[--g_orphanN];
    }
}

// ShipReplay: our spawner's finished builds become reservations (v1 ShipSpawnReplayFrame step 2: the record asked for it
// if the class matches, else a pending record of the class built, else a free hull).
void TakeBuilt() {
    uint32_t tag = 0, cls = 0; void* ent = nullptr;
    while (sdk::spawn::TakeBuiltShip(&tag, &cls, &ent)) {
        ++g_resGot;
        Bound* to = ById(tag);
        if (!to || to->ent || to->res || to->cls != cls) {
            to = nullptr;
            for (Bound& x : g_b) if (x.used && !x.ent && !x.res && x.cls == cls) { to = &x; break; }
            if (to) ++g_resGiven;
        }
        if (!to) {   // run 10: 2 class misses sailed on as guest-only ships for ~50 s (A3 2-3): removed once settled
            ++g_resOrphan;
            AddOrphan(ent, tick::WorldGen(), clock::NowUs());
            LOGI("[Ship] replay hull %p class %u for %08X: no record of that class wants it, removed in %llu ms\n", ent, cls, tag,
                 (unsigned long long)(kSettleUs / 1000));
            continue;
        }
        to->res = ent; to->resGen = tick::WorldGen(); to->resUs = clock::NowUs();
        sdk::naval::ship::Track(ent);   // [Coop] RemoveOnce
    }
}

bool IsResOther(void* ent, const Bound* self) {   // reserved for another record, or an orphan waiting for its removal
    for (int i = 0; i < g_orphanN; ++i) if (g_orphan[i].ent == ent) return true;
    for (const Bound& o : g_b) if (&o != self && o.used && o.res == ent) return true;
    return false;
}

void Bind() {
    void* mine = sdk::naval::ship::PlayerShip();
    const int n = sdk::naval::ship::List(g_list, kMax);
    if (Cfg().shipReplay) {
        TakeBuilt(); RemoveSettledOrphans();
        float me[3]; if (avatar::LocalPos(me)) sdk::spawn::SetShipAvoid(me, kNearM + 200.0f);   // out of A3's 1 km, with margin
    }
    for (Bound& b : g_b) {
        if (!b.used || b.ent || net::HostNowUs() - b.lastRxUs > 1000000) continue;
        if (!b.cls) { ++g_noClass; continue; }
        int best = -1; float bestD = kBindM * kBindM;
        if (b.res) {   // the hull built for this record, wherever it spawned
            if (clock::NowUs() - b.resUs < kSettleUs) { ++g_settleWaits; continue; }
            for (int i = 0; i < n && b.resGen == tick::WorldGen(); ++i) if (g_list[i].ent == b.res) { best = i; bestD = Planar2(g_list[i].pos, b.last); break; }
            if (best < 0) {   // not (yet) on the naval list: kept while it is still a ship of this world
                if (b.resGen != tick::WorldGen() || !sdk::naval::ship::IsShip(b.res) || sdk::naval::ship::RemoveRequested(b.res)) {
                    sdk::naval::ship::Untrack(b.res); b.res = nullptr; ++g_resLost;
                }
                continue;
            }
            ++g_resBound;
            b.ours = true;
        }
        if (best < 0) for (int i = 0; i < n; ++i) {   // no reservation: the nearest free hull of the class
            const sdk::naval::ship::Hull& h = g_list[i];
            if (h.ent == mine || h.cls != b.cls || h.cls == sdk::naval::ship::kJackdaw || IsResOther(h.ent, &b)) continue;
            bool taken = false;
            for (const Bound& o : g_b) if (o.used && o.ent == h.ent) { taken = true; break; }
            if (taken) continue;
            if (Cfg().shipLook == 1 && b.haveLook && b.look.tplId) {   // [Coop] ShipLook: not a hull of another template
                const LookE* le = LookOf(h.ent);
                if (le && le->look.tplId && le->look.tplId != b.look.tplId) { ++g_lookSkip; continue; }
            }
            const float d = Planar2(h.pos, b.last);
            if (d < bestD) { bestD = d; best = i; }
        }
        if (best < 0) {
            const shipwire::Look* lk = Cfg().shipLook == 1 && b.haveLook && b.look.tplId ? &b.look : nullptr;
            if (Cfg().shipReplay && sdk::spawn::WantShip(b.cls, b.netId, lk)) ++g_wantsAsked;
            continue;
        }
        if (b.res && b.res != g_list[best].ent) sdk::naval::ship::Untrack(b.res);
        b.res = nullptr;
        b.ent = g_list[best].ent; b.gen = tick::WorldGen(); b.hist = 0; ++g_binds;
        sdk::naval::ship::Track(b.ent);   // [Coop] RemoveOnce
        b.wj = Jit{}; b.aj = Jit{}; b.oj = Jit{}; b.haveW = false; b.lastWUs = 0;
        b.driveOff = sdk::naval::ship::DriveOff(b.ent, &b.comp, &b.saved);
        if (b.driveOff) ++g_driveOff; else ++g_noDrive;
        static uint32_t s_lines = 0;
        if (s_lines++ < 200) LOGI("[Ship] bind %08X class %u -> hull %p at %.0f m from its host ship, drive off %d host %llu us\n", b.netId,
                                  (unsigned)b.cls, b.ent, sqrtf(bestD), b.driveOff ? 1 : 0, (unsigned long long)net::HostNowUs());
        CrashCtx::Crumb("ship bind", (uint32_t)(uintptr_t)b.ent, b.netId);
        if (Cfg().naval) {   // the bound hull is the host's ship: its damage goes there (engine/pvp detour)
            b.gcl = sdk::naval::ship::Logic(b.ent);
            if (b.gcl) sdk::naval::pvp::SetReplica((int)(&b - g_b), b.gcl, b.ent, b.netId);
        }
    }
}

void Drive(uint64_t nowUs) {
    const int64_t T = (int64_t)net::HostAtLocal(nowUs) - (int64_t)Cfg().aiShipDelayMs * 1000;
    for (Bound& b : g_b) {
        if (!b.used || !b.ent) continue;
        const bool engineRemoved = sdk::naval::ship::RemoveRequested(b.ent);   // [Coop] RemoveOnce: a travel's World sweep
        if (!sdk::naval::ship::IsShip(b.ent) || b.gen != tick::WorldGen() || engineRemoved) {   // freed: no restore
            CrashCtx::Crumb("hull lost", (uint32_t)(uintptr_t)b.ent, b.netId);
            if (engineRemoved) { ++g_engineRemoved; LOGI("[Ship] bound hull %p of %08X: the engine queued its removal; forgotten, not removed again\n", b.ent, b.netId); }
            sdk::naval::ship::Untrack(b.ent);
            sdk::naval::ship::ClearSail(b.sailComp); b.sailComp = 0;
            sdk::naval::pvp::SetReplica((int)(&b - g_b), nullptr, nullptr, 0);
            if (b.parked) { b.parked = false; b.used = false; }   // [Coop] ShipReentry: nothing left to keep
            b.pairLogged = false; b.cripPosted = false;
            b.ent = nullptr; b.driveOff = false; b.ours = false; b.gcl = nullptr; ++g_unbinds; continue;
        }
        if (b.parked) continue;   // [Coop] ShipReentry: no drive, no mirror until the ship is back in the radius
        if (Cfg().shipLook && b.haveLook && !b.pairLogged) {   // [Coop] ShipLook: the pair's oracle line, once per bind / look
            b.pairLogged = true; ++g_lookPairs;
            const LookE* le = LookOf(b.ent);
            const bool eq = le && le->look.tplId == b.look.tplId && le->look.selId == b.look.selId && LookHash(le->look) == LookHash(b.look);
            if (!le) ++g_lookLocalUnknown; else if (eq) ++g_lookEq; else ++g_lookNe;
            static uint32_t s_pl = 0;
            if (s_pl++ < 1000)
                LOGI("[ShipLook] pair %08X class %u host tpl %016llX sel %016llX keys %d hash %08X | local %s tpl %016llX sel %016llX keys %d hash %08X | eq %d ours %d host %llu us\n",
                     b.netId, (unsigned)b.cls, (unsigned long long)b.look.tplId, (unsigned long long)b.look.selId, b.look.n, LookHash(b.look),
                     le ? "known" : "unknown", le ? (unsigned long long)le->look.tplId : 0ull, le ? (unsigned long long)le->look.selId : 0ull,
                     le ? le->look.n : -1, le ? LookHash(le->look) : 0u, eq ? 1 : 0, b.ours ? 1 : 0, (unsigned long long)net::HostAtLocal(nowUs));
        }
        if (Cfg().shipDamage && b.haveDmg && !b.boarding && nowUs - b.dmgApplyUs >= 250000) {   // [Coop] ShipDamage, 4 Hz
            b.dmgApplyUs = nowUs;
            int res;
            if (Cfg().shipDamage == 1) res = sdk::naval::state::Write(b.ent, b.dmg);
            else {   // 2: measure only
                static shipwire::Damage s_l; static int s_idx[8];
                res = sdk::naval::state::Read(b.ent, &s_l) ? shipwire::DamageDiff(b.dmg, s_l, s_idx, 8) : -2;
            }
            if (res == 0) ++g_dmgEq; else if (res > 0) { if (Cfg().shipDamage == 1) { ++g_dmgSet; g_dmgStages += (uint32_t)res; } else ++g_dmgNe; }
            else if (res == -1) ++g_dmgMis; else ++g_dmgFail;
            if (res != b.dmgLast || res > 0) {   // every write is logged (the judge pairs it with the host change)
                static uint32_t s_dl = 0;
                if (s_dl++ < 1000) LOGI("[ShipDamage] bound %08X: %s %d (host n %d sig %08X) host %llu us\n", b.netId,
                                        res >= 0 ? (Cfg().shipDamage == 1 ? "wrote" : "differ") : (res == -1 ? "layout differs" : "unreadable"), res,
                                        b.dmg.n, b.dmg.sig, (unsigned long long)net::HostAtLocal(nowUs));
                b.dmgLast = res;
            }
        }
        if (Cfg().shipSails && b.hostSail >= 0) {   // [Coop] ShipSails: check what the last apply left, then (re)register
            sdk::naval::ship::Requested q{};
            if (sdk::naval::ship::GetRequested(b.ent, &q)) { if ((int)q.sail == b.hostSail) ++g_sailEq; else ++g_sailNe; }
            if (Cfg().shipSails == 1) {   // 2 = measure only (the control)
                b.sailComp = sdk::naval::ship::SetSail(b.ent, (uint32_t)b.hostSail);
                if (!b.sailComp) ++g_sailNoComp;
            }
        }
        if (b.boarding) continue;   // [Coop] Boarding: our copy runs this ship's boarding; the host's pose and hull wait
        // S-sea-defaults run 1: a hull bound while its GcLShip did not answer yet kept no gcl, so a ramming sink on the
        // host (150 -> -1250) never reached it: the lookup is retried once a second
        if (Cfg().naval && !b.gcl && nowUs - b.gclTryUs >= 1000000) {
            b.gclTryUs = nowUs;
            b.gcl = sdk::naval::ship::Logic(b.ent);
            if (b.gcl) sdk::naval::pvp::SetReplica((int)(&b - g_b), b.gcl, b.ent, b.netId);
        }
        if (Cfg().naval && b.gcl && b.hostMax > 0.0f) {   // the host's hull, through our hull's own setter (cripple, sink)
            float lh = -1.0f, lm = -1.0f; int lc = -1;
            // [Coop] NavalMaxMirror: the host's max first, so the setter's cripple floor (settings+0x58 x max) and the hull
            // ratio match the host's; re-checked every tick (the ship's data setter sub_1226A70 may reset it)
            if (Cfg().navalMaxMirror && sdk::naval::pvp::ShipHull(b.gcl, b.ent, &lh, &lm, &lc) && fabsf(lm - b.hostMax) > 0.01f) {
                const bool ok = sdk::naval::pvp::SetMaxHullEngine(b.gcl, b.ent, b.hostMax);
                float nm = -1.0f; sdk::naval::pvp::ShipHull(b.gcl, b.ent, nullptr, &nm, nullptr);
                if (ok) ++g_navMaxSets; else ++g_navMaxFail;
                b.tried = false;   // the hull goes through the setter again against the new max
                static uint32_t s_mx = 0;
                if (s_mx++ < 500)
                    LOGI("[Naval] max %08X %.1f -> %.1f (host %.1f) ok %d host %llu us\n", b.netId, lm, nm, b.hostMax, ok ? 1 : 0,
                         (unsigned long long)net::HostAtLocal(nowUs));
            }
            if (Cfg().shipCripple && !b.hostCrip) b.cripPosted = false;   // repaired on the host: a new cripple may post again
            if (Cfg().shipCripple && b.hostCrip == 1 && !b.hostSink && !b.cripPosted) {   // [Coop] ShipCripple (ship-visuals.md R4)
                b.cripPosted = true;
                const uint32_t st = sdk::naval::rules::States(b.gcl, b.ent);
                const bool posted = st && !(st & (sdk::naval::rules::kCrippled | sdk::naval::rules::kSinking | sdk::naval::rules::kSunk)) &&
                                    sdk::naval::rules::PostCripple(b.gcl, b.ent);
                if (posted) ++g_cripPosts; else ++g_cripFail;
                LOGI("[Naval] bound ship %08X: the host's is crippled, cripple event posted %d (state %02X) host %llu us\n", b.netId, posted ? 1 : 0, st,
                     (unsigned long long)net::HostAtLocal(nowUs));
            }
            if (b.hostSink && sdk::naval::pvp::ShipHull(b.gcl, b.ent, &lh, &lm, &lc)) {
                // S-naval run 3: a host ship rammed from 900 to -400 sank there, while our setter floored the same value at
                // 1 and crippled ours (its cripple rule saw no attacker here): the host's sink is the engine's sink event
                // here, and the hull follows raw (no setter transitions)
                if (!b.sinkPosted) {
                    b.sinkPosted = true;
                    const uint32_t st = sdk::naval::rules::States(b.gcl, b.ent);
                    const bool posted = !(st & (sdk::naval::rules::kSinking | sdk::naval::rules::kSunk)) && sdk::naval::rules::PostSink(b.gcl, b.ent);
                    LOGI("[Naval] bound ship %08X: the host's is sinking, sink event posted %d (state %02X) host %llu us\n", b.netId, posted ? 1 : 0, st,
                         (unsigned long long)net::HostAtLocal(nowUs));
                }
                if (fabsf(lh - b.hostHull) > 0.01f) {
                    sdk::naval::pvp::SetHull(b.gcl, b.hostHull);
                    float nh = -1.0f; sdk::naval::pvp::ShipHull(b.gcl, b.ent, &nh, nullptr, nullptr);
                    LOGI("[Naval] mirror %08X hull %.1f -> %.1f (host %.1f/%.1f crip %d) local crip %d -> %d ok 1 host %llu us\n", b.netId, lh, nh,
                         b.hostHull, b.hostMax, b.hostCrip, lc, lc, (unsigned long long)net::HostAtLocal(nowUs));
                }
            } else if (sdk::naval::pvp::ShipHull(b.gcl, b.ent, &lh, &lm, &lc)) {
                if (fabsf(lh - b.hostHull) > 0.01f && (!b.tried || b.hostHull != b.lastTried)) {
                    b.lastTried = b.hostHull; b.tried = true;
                    const bool ok = sdk::naval::pvp::SetHullEngine(b.gcl, b.ent, b.hostHull);
                    if (ok) ++g_navMirrors; else ++g_navMirrorFail;
                    float nh = -1.0f; int nc = -1;
                    sdk::naval::pvp::ShipHull(b.gcl, b.ent, &nh, nullptr, &nc);
                    static uint32_t s_ml = 0;
                    if (s_ml++ < 2000)
                        LOGI("[Naval] mirror %08X hull %.1f -> %.1f (host %.1f/%.1f crip %d) local crip %d -> %d ok %d host %llu us\n", b.netId, lh, nh,
                             b.hostHull, b.hostMax, b.hostCrip, lc, nc, ok ? 1 : 0, (unsigned long long)net::HostAtLocal(nowUs));
                    lc = nc;
                }
                if (b.localKnown && lc != b.localCrip)
                    LOGI("[Naval] bound ship %08X crippled %d -> %d (host %d) host %llu us\n", b.netId, b.localCrip, lc, b.hostCrip, (unsigned long long)net::HostAtLocal(nowUs));
                b.localCrip = lc; b.localKnown = true;
            } else b.gcl = nullptr;
        }
        // jitter on what the hull actually did since the last write (v1 [ShipSmooth]: frames over 15 m/s^2, steps over 1 m)
        float a[3], q[4];
        if (sdk::naval::ship::Pose(b.ent, a, q) && b.haveW) {   // residual: what moved the hull between our write and this read
            const float r = sqrtf((a[0] - b.lastW[0]) * (a[0] - b.lastW[0]) + (a[1] - b.lastW[1]) * (a[1] - b.lastW[1]) + (a[2] - b.lastW[2]) * (a[2] - b.lastW[2]));
            ++g_resN; g_resSum += r; if (r > 0.001f) ++g_res1; if (r > 0.005f) ++g_res5; if (r > 0.02f) ++g_res20;
        }
        // A1 (corrected 2026-11-30, pre-registered before run 14): the pose read here is the previous frame's write (run 13:
        // residual 0 on 60196 reads), so it is paired with that write's tick time. The old pairing with this tick's time
        // charged every uneven frame time as acceleration: natural engine ships on the host scored 17.10 % with it.
        if (sdk::naval::ship::Pose(b.ent, a, q)) {
            bool over = false; float st = 0;
            if (JitStep(b.oj, a, nowUs, &over, &st)) { ++g_oldFrames; if (over) ++g_oldOver; }   // the old pairing, recorded
            if (b.haveW && JitStep(b.aj, a, b.lastWUs, &over, &st)) { ++g_accFrames; if (over) ++g_accJit; if (st > 1.0f) ++g_pops; }
        }
        interp::Pose p;
        const interp::How how = b.buf.Sample(T, kExtrapUs, p);
        if (how == interp::How::Empty) continue;
        if (how == interp::How::Extrap) ++g_ext;
        HookMath::Quaternion qq; qq.x = p.quat[0]; qq.y = p.quat[1]; qq.z = p.quat[2]; qq.w = p.quat[3];
        HookMath::Transform m; HookMath::ToMatrix(&qq, &m);
        m.M41 = p.pos[0]; m.M42 = p.pos[1]; m.M43 = p.pos[2]; m.M44 = 1.0f;
        sdk::naval::ship::Drive(b.ent, m, true);
        ++g_writes;
        { bool over = false; float st = 0; if (JitStep(b.wj, p.pos, nowUs, &over, &st)) { ++g_wFrames; if (over) ++g_wOver; } }
        memcpy(b.lastW, p.pos, sizeof(b.lastW)); b.haveW = true; b.lastWUs = nowUs;
    }
    ++g_frames;
}

void Expire() {
    for (Bound& b : g_b) {
        if (!b.used) continue;
        if (b.parked) {   // [Coop] ShipReentry: kept until its ship comes back or the park time ends
            if (clock::NowUs() - b.parkUs < (uint64_t)Cfg().shipReentryParkSec * 1000000ull) continue;
            ++g_parkExpired;
            LOGI("[Ship] park %08X over after %d s: hull %p let go\n", b.netId, Cfg().shipReentryParkSec, b.ent);
            Unbind(b); b.used = false; continue;
        }
        if (net::HostNowUs() - b.lastRxUs > kRxGoneUs) { Unbind(b); b.used = false; }
    }
}

// ---- measures --------------------------------------------------------------------------------------------------------
uint64_t g_lastStatsUs = 0, g_lastTrackUs = 0, g_lastStreamTickUs = 0;
uint32_t s_trackLines = 0;

void Track(uint64_t nowUs) {
    if (nowUs - g_lastTrackUs < kTrackUs || s_trackLines >= 20000) return;
    g_lastTrackUs = nowUs;
    float me[3];
    if (!avatar::LocalPos(me)) return;
    const uint64_t host = net::HostAtLocal(nowUs);   // the time this tick's poses stand for (run 10 fix, above)
    struct C { uint32_t id; void* ent; float d; void* gcl; };
    C c[kMax]; int nc = 0;
    if (net::IsHost()) { for (const HostShip& h : g_host) if (h.used && h.lastSentUs == g_lastStreamTickUs) /* streamed this cycle only */ { float p[3], q[4]; if (sdk::naval::ship::Pose(h.ent, p, q)) c[nc++] = C{ h.netId, h.ent, Planar2(p, me), h.gcl }; } }
    else for (const Bound& b : g_b) if (b.used && b.ent) { float p[3], q[4]; if (sdk::naval::ship::Pose(b.ent, p, q)) c[nc++] = C{ b.netId, b.ent, Planar2(p, me), b.gcl }; }
    for (int i = 1; i < nc; ++i) { const C x = c[i]; int j = i - 1; while (j >= 0 && c[j].d > x.d) { c[j + 1] = c[j]; --j; } c[j + 1] = x; }
    for (int i = 0; i < nc && i < 8; ++i) {
        float p[3], q[4];
        if (!sdk::naval::ship::Pose(c[i].ent, p, q)) continue;
        ++s_trackLines;
        float hp = -1.0f, mx = -1.0f; int cr = -1;
        if (Cfg().naval) sdk::naval::pvp::ShipHull(c[i].gcl, c[i].ent, &hp, &mx, &cr);
        LOGI("[Ship] track %08X %s pos %.2f %.2f %.2f dist %.0f host %llu us hull %.1f/%.1f crip %d\n", c[i].id, net::IsHost() ? "host" : "bound", p[0], p[1], p[2],
             sqrtf(c[i].d), (unsigned long long)host, hp, mx, cr);
    }
}

void Stats(uint64_t nowUs) {
    if (nowUs - g_lastStatsUs < kStatsUs) return;
    g_lastStatsUs = nowUs;
    if (Cfg().navNullGuard) {
        static uint32_t s_lastTaken = 0;
        const uint32_t t = sdk::naval::rules::NavNullTaken();
        if (t != s_lastTaken) { LOGW("[Ship] nav null guard took the null exit %u time(s) (crash 0x01A64ADA avoided)\n", t); s_lastTaken = t; }
    }
    if (Cfg().clientLookupGuard) {
        sdk::spawn::keys::LookupSkip k;
        while (sdk::spawn::keys::NextLookupSkip(&k))
            LOGW("[Ship] client lookup guard skipped request %08X (handle %08X vt %08X owner %08X vt %08X spec %08X state %d type %d owns %d) in client %08X vt %08X (crash 0x005BC9F8 avoided; %u in all)\n",
                 (uint32_t)k.req, (uint32_t)k.h, k.vt, k.owner, k.ownerVt, k.spec, (int)k.state, (int)k.type, (int)k.owns, (uint32_t)k.client, k.clientVt,
                 sdk::spawn::keys::LookupSkipped());
    }
    if (Cfg().propCacheGuard) {
        static uint32_t s_lastCleared = 0;
        const uint32_t c = sdk::naval::rules::PropCacheCleared();
        if (c != s_lastCleared) { LOGI("[Ship] prop cache guard: %u state-4 releases resolved again\n", c); s_lastCleared = c; }
    }
    if (Cfg().shipLook || Cfg().shipDamage || Cfg().shipReentry || Cfg().shipCripple) {
        const sdk::spawn::LookStats ls = sdk::spawn::GetLookStats();
        if (net::IsHost())
            LOGI("[Stats] shipstate host look sent=%u unknown=%u captured=%u dropped=%u pumped=%u | damage sent=%u changes=%u readFail=%u | reentry kept=%u back=%u gone=%u\n",
                 h_lookSent, h_lookUnknown, ls.captured, ls.dropped, g_lookPumped, h_dmgSent, h_dmgChanges, h_dmgReadFail,
                 [] { int k = 0; for (const Remem& m : g_rem) if (m.ent) ++k; return k; }(), h_reentries, h_remGone);
        else
            LOGI("[Stats] shipstate guest look rx=%u pairs=%u eq=%u ne=%u localUnknown=%u skip=%u replaySet=%u replayMiss=%u captured=%u dropped=%u | "
                 "damage rx=%u eq=%u set=%u stages=%u ne=%u layoutDiff=%u fail=%u | cripple posts=%u fail=%u | reentry parks=%u back=%u expired=%u\n",
                 g_lookRx, g_lookPairs, g_lookEq, g_lookNe, g_lookLocalUnknown, g_lookSkip, ls.replaySet, ls.replayMiss, ls.captured, ls.dropped,
                 g_dmgRx, g_dmgEq, g_dmgSet, g_dmgStages, g_dmgNe, g_dmgMis, g_dmgFail, g_cripPosts, g_cripFail, g_parks, g_reentries, g_parkExpired);
    }
    if (net::IsHost()) {
        LOGI("[Stats] ships host tracked=%d sent=%u removed=%u full=%u | natural jitter frames=%u over15=%u (%.2f%%) prevTick frames=%u over15=%u (%.2f%%)\n",
             h_tracked, h_sent, h_removed, h_full, h_natFrames, h_natOver, h_natFrames ? 100.0 * h_natOver / h_natFrames : 0.0,
             h_natPFrames, h_natPOver, h_natPFrames ? 100.0 * h_natPOver / h_natPFrames : 0.0);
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
        void* mine = sdk::naval::ship::PlayerShip();
        const int n = sdk::naval::ship::List(g_list, kMax);
        for (int i = 0; i < n; ++i) {
            const sdk::naval::ship::Hull& h = g_list[i];
            if (h.ent == mine || h.cls == sdk::naval::ship::kJackdaw || Planar2(h.pos, me) > kNearM * kNearM) continue;
            ++local1k;
            bool isBound = false;
            for (const Bound& b : g_b) if (b.used && b.ent == h.ent) { isBound = true; break; }
            if (!isBound) {
                ++guestOnly1k;
                static uint32_t s_goLines = 0;
                if (s_goLines++ < 200) LOGI("[Ship] guest-only hull %p class %u at %.0f m pos %.1f %.1f %.1f\n", h.ent, (unsigned)h.cls, sqrtf(Planar2(h.pos, me)),
                                            h.pos[0], h.pos[1], h.pos[2]);
            }
        }
    }
    LOGI("[Stats] ships guest entries=%d bound=%d bound1k=%d unbound1k=%d local1k=%d guestOnly1k=%d rx=%u binds=%u unbinds=%u noClass=%u "
         "writes=%u ext=%u driveOff=%u noDrive=%u frames=%u | jitter accFrames=%u over15=%u (%.2f%%) pops=%u | declined=%u herderPassed=%u\n",
         entries, bound, bound1k, unbound1k, local1k, guestOnly1k, g_rx, g_binds, g_unbinds, g_noClass, g_writes, g_ext, g_driveOff, g_noDrive,
         g_frames, g_accFrames, g_accJit, g_accFrames ? 100.0 * g_accJit / g_accFrames : 0.0, g_pops, sdk::spawn::keys::NavalDeclined(), sdk::spawn::keys::HerderPassed());
    g_rx = 0; g_noClass = 0;
    LOGI("[Stats] shipdiag written curve frames=%u over15=%u (%.2f%%) | residual n=%u mean=%.4f m >1mm=%u >5mm=%u >20mm=%u | old pairing frames=%u over15=%u (%.2f%%)\n",
         g_wFrames, g_wOver, g_wFrames ? 100.0 * g_wOver / g_wFrames : 0.0, g_resN, g_resN ? g_resSum / g_resN : 0.0, g_res1, g_res5, g_res20,
         g_oldFrames, g_oldOver, g_oldFrames ? 100.0 * g_oldOver / g_oldFrames : 0.0);
    if (Cfg().shipSails && !net::IsHost())
        LOGI("[Stats] shipsails applied=%u eq=%u ne=%u noComp=%u\n", sdk::naval::ship::SailApplied(), g_sailEq, g_sailNe, g_sailNoComp);
    if (Cfg().shipReplay) {
        const sdk::spawn::ShipStats s = sdk::spawn::GetShips();
        LOGI("[Stats] shipreplay removed=%u engineRemoved=%u watchHits=%u watchFull=%u settleWaits=%u nearSpawn=%u cloneFail=%u lib=%u libCls=%u wants=%u asked=%u noSpec=%u throttle=%u gaveUp=%u fired=%u submitFail=%u built=%u classMiss=%u "
             "timeouts=%u badSpec=%u unarmed=%u busy=%u (st1 %u st2 %u bad %u other %u) declSlot=%u | res got=%u given=%u orphan=%u bound=%u lost=%u | ownerSwap=%u miss=%u late=%u "
             "bw restored=%u decl=%u kept=%u early=%u | redir=%u fail=%u owned=%u | inf live=%u dead=%u reqDtor=%u | fo4=%u fo10=%u fo19=%u\n",
             g_removed, g_engineRemoved, sdk::naval::ship::RemoveWatchHits(), sdk::naval::ship::RemoveWatchFull(), g_settleWaits, s.nearSpawn, s.cloneFail, s.lib, s.libCls, s.wants, g_wantsAsked, s.noSpec, s.throttle, s.gaveUp, s.fired, s.submitFail, s.built, s.classMiss, s.timeouts,
             s.badSpec, s.unarmed, s.busy, s.busy1, s.busy2, s.busyBad, s.busyOther, s.declSlot, g_resGot, g_resGiven, g_resOrphan, g_resBound, g_resLost, s.ownerSwap, s.ownerSwapMiss,
             s.lateRestore, s.bwRestored, s.bwRestoredDecl, s.bwKept, s.bwEarly, s.redir, s.redirFail, s.redirOwned, s.infLive, s.infDead, s.reqDtor,
             s.adopt4, s.adopt10, s.released19);
    }
}

// ---- [Coop] Naval: hulls by ownership (docs/v2/evidence/pvp-2026-12-01.md; phase 5) -------------------------------------
// The host owns its AI ships' hulls. A guest hit on a bound hull goes to the host (kNavalHit), which queues the engine's
// own ShipDamageEvent on its ship with its ghost of the guest's Jackdaw as the attacker; the hull comes back in the stream
// and the guest's hull takes it through its own setter. An AI ship's hit on a partner's ghost goes to that partner
// (kNavalAiHit), whose copy queues the event on its own Jackdaw with the bound hull of that ship as the attacker.
struct NavIn { uint8_t peer; uint16_t type; uint32_t netId; sdk::naval::pvp::Hit h; };
NavIn    g_nin[32]; int g_ninN = 0;
uint32_t n_tx = 0, n_txFail = 0, n_rx = 0, n_applied = 0, n_applyFail = 0, n_noShip = 0, n_noAttacker = 0, n_test = 0, n_aiTest = 0;
uint64_t g_navTestUs = 0, g_navAiTestUs = 0;
uint32_t g_navTarget = 0;
void*    g_selfGcl = nullptr; void* g_selfGclOf = nullptr; uint64_t g_selfGclUs = 0;

// Host: which peer hit which AI ship last, and when (the AI-hit relay's gate).
constexpr uint64_t kEngageUs = 180000000;
struct Engage { uint8_t peer; uint32_t netId; uint64_t us; };
Engage   g_engage[32] = {};
uint32_t n_aiGated = 0;
void NoteEngage(uint8_t peer, uint32_t netId, uint64_t nowUs) {
    int slot = 0;
    for (int i = 0; i < 32; ++i) {
        if (g_engage[i].us && g_engage[i].peer == peer && g_engage[i].netId == netId) { slot = i; break; }
        if (g_engage[i].us < g_engage[slot].us) slot = i;   // else the oldest
    }
    g_engage[slot] = Engage{ peer, netId, nowUs };
}
bool Engaged(int peer, uint32_t netId, uint64_t nowUs) {
    for (const Engage& e : g_engage) if (e.us && e.peer == peer && e.netId == netId && nowUs - e.us <= kEngageUs) return true;
    return false;
}

void OnNaval(const net::InEvent& in) {
    if ((in.ev.type != wire::kNavalHit && in.ev.type != wire::kNavalAiHit) || !Cfg().naval) return;
    if ((in.ev.type == wire::kNavalHit) != net::IsHost()) return;   // kNavalHit only to the host, kNavalAiHit only from it
    if (in.ev.type == wire::kNavalAiHit && in.peer != 0) return; // review 2026-12-05 (F1): host authority; a relayed record carries its origin guest, never 0
    net::Reader r(in.ev.data, in.ev.len);
    NavIn n{}; n.peer = in.peer; n.type = in.ev.type; n.netId = in.ev.netId;
    if (!shiphit::Read(r, n.h)) return;
    ++n_rx;
    if (g_ninN < 32) g_nin[g_ninN++] = n;
}

bool SendNaval(uint8_t peer, uint16_t type, uint32_t netId, const sdk::naval::pvp::Hit& h, const char* what, uint64_t nowUs) {
    net::Event e; e.type = type; e.netId = netId;
    net::Writer w(e.data, sizeof(e.data));
    shiphit::Write(w, h);
    e.len = (uint8_t)w.size();
    const bool ok = net::PostEvent(peer, e);
    if (ok) ++n_tx; else ++n_txFail;
    LOGI("[Naval] %s: peer %u ship %08X ammo %u flags %u damage %.1f volley %08X ok %d host %llu us\n", what, peer, netId, h.ammo, h.flags, h.damage,
         h.volley, ok ? 1 : 0, (unsigned long long)net::HostAtLocal(nowUs));
    return ok;
}

sdk::naval::pvp::Hit TestHit(const float at[3], const float from[3], float damage, uint32_t volley) {
    sdk::naval::pvp::Hit t{};
    float d[3] = { at[0] - from[0], at[1] - from[1], 0.0f };
    const float l = sqrtf(d[0] * d[0] + d[1] * d[1]);
    for (int k = 0; k < 3; ++k) { t.pos[k] = at[k]; t.dir[k] = l > 0.5f ? d[k] / l : 0.0f; t.normal[k] = -t.dir[k]; }
    t.pos[2] += 2.0f;
    // the engine's own override hit (sub_1228720 0x1228A86..0x1228AE6): +0x154 1, +0x40 damage, +0x50 12, +0x4C 7, +0x58 -1
    t.collided = 7; t.ammo = 12; t.crewSide = -1; t.flags = 4; t.damage = damage; t.modifier = 1.0f; t.volley = volley;
    return t;
}

void NavalTick(uint64_t nowUs) {
    void* mine = sdk::naval::ship::PlayerShip();
    sdk::naval::pvp::SetSelf(mine);
    if (mine != g_selfGclOf || (!g_selfGcl && nowUs - g_selfGclUs > 1000000)) {
        g_selfGclOf = mine; g_selfGclUs = nowUs; g_selfGcl = mine ? sdk::naval::ship::Logic(mine) : nullptr;
        sdk::naval::pvp::SetSelfGcl(g_selfGcl);
    }
    const bool host = net::IsHost();
    if (!host) sdk::naval::pvp::SetHostCovers(sdk::naval::ship::IsShip(peership::GhostEntity(0)));   // UNVERIFIED: the host has ours iff we have its
    sdk::naval::pvp::NavalHit nh{};
    while (sdk::naval::pvp::TakeNaval(&nh)) {
        if (nh.kind == 1 && !host) SendNaval(0, wire::kNavalHit, nh.netId, nh.h, "hit relayed to the host", nowUs);
        else if (nh.kind == 2 && host) {
            // S-sea-defaults run 4: the host's AI ships fired at the guest's ghost unprovoked (91 hits in 7 min; the host's own
            // ship took none) and the relay sank the guest at 507 s, though no AI ship was hostile to it in its own world.
            // An AI ship's hit on a partner's ghost goes to that partner only while that partner has hit that ship within the
            // last kEngageUs (it fights back); UNVERIFIED: AI ships that hunt a wanted partner (its notoriety) are not relayed.
            if (Engaged(nh.slot, nh.netId, nowUs)) SendNaval((uint8_t)nh.slot, wire::kNavalAiHit, nh.netId, nh.h, "ai hit relayed to the ghost's owner", nowUs);
            else if (++n_aiGated <= 20 || n_aiGated % 50 == 0)
                LOGI("[Naval] ai hit on peer %u's ghost by ship %08X not relayed: that peer has not hit it within %llu s (gated %u)\n", nh.slot,
                     nh.netId, (unsigned long long)(kEngageUs / 1000000), n_aiGated);
        }
    }
    for (int i = 0; i < g_ninN; ++i) {
        const NavIn& n = g_nin[i];
        void* target = nullptr; void* attacker = nullptr; float before = -1.0f, mx = -1.0f; int crip = -1;
        if (host) {   // the guest hit our AI ship: its ghost here stands for its Jackdaw
            NoteEngage(n.peer, n.netId, nowUs);   // that ship may now fight back at the guest (the AI-hit relay's gate)
            for (const HostShip& h : g_host) if (h.used && h.netId == n.netId) { target = h.ent; sdk::naval::pvp::ShipHull(h.gcl, h.ent, &before, &mx, &crip); break; }
            attacker = peership::GhostEntity(n.peer);
        } else {      // the host's AI ship hit our ghost there: our bound hull of it stands for it
            target = mine;
            if (Bound* b = ById(n.netId)) attacker = b->ent;
            sdk::naval::pvp::ShipHull(g_selfGcl, mine, &before, &mx, &crip);
        }
        if (!target) ++n_noShip;
        if (!attacker) ++n_noAttacker;
        const bool ok = target && sdk::naval::pvp::Apply(target, attacker, n.h);   // attacker may be null (engine/pvp Apply)
        if (ok) ++n_applied; else ++n_applyFail;
        LOGI("[Naval] %s %08X from peer %u: volley %08X damage %.1f ok %d (target %p attacker %p) hull %.1f/%.1f crip %d host %llu us\n",
             host ? "hit applied on host ship" : "ai hit applied from", n.netId, n.peer, n.h.volley, n.h.damage, ok ? 1 : 0, target, attacker,
             before, mx, crip, (unsigned long long)net::HostAtLocal(nowUs));
    }
    g_ninN = 0;
#ifdef AC4COOP_DEVTOOLS
    float me[3], q[4];
    // [Dev] NavalTestHitSec (guest): a synthetic hit on one bound hull (sticky while it floats) every N s, 8 % of its max
    if (const int sec = Cfg().devNavalTestHitSec; sec > 0 && !host && mine && sdk::naval::ship::Pose(mine, me, q)) {
        if (!g_navTestUs) g_navTestUs = nowUs;
        if (nowUs - g_navTestUs >= (uint64_t)sec * 1000000) {
            g_navTestUs = nowUs;
            // with Dev.BoardTestSec, a crippled target is left for the boarding test (another hit would sink it)
            // S-board run 1: every target was a class-1 gunboat, and gunboats sink without a cripple (3 of 3 went Normal ->
            // Sinking); with the boarding test only boardable classes are hit (2 Schooner .. 6 ManOfWar, engine/ship.h)
            auto spent = [](const Bound& b) {
                return b.hostHull <= 0.0f || (Cfg().devBoardTestSec > 0 && (b.hostCrip || b.cls < 2 || b.cls > 6)) || b.boarding;
            };
            Bound* t = ById(g_navTarget);
            if (!t || !t->ent || t->hostMax <= 0.0f || spent(*t)) {
                t = nullptr; float best = 1000.0f * 1000.0f;
                for (Bound& b : g_b) {
                    float p[3], bq[4];
                    if (!b.used || !b.ent || b.hostMax <= 0.0f || spent(b) || !sdk::naval::ship::Pose(b.ent, p, bq)) continue;
                    const float d = Planar2(p, me);
                    if (d < best) { best = d; t = &b; }
                }
            }
            float p[3], bq[4];
            if (t && sdk::naval::ship::Pose(t->ent, p, bq)) {
                g_navTarget = t->netId;
                const float pct = Cfg().devNavalTestHitPct > 0 ? 0.01f * (float)Cfg().devNavalTestHitPct : 0.08f;
                SendNaval(0, wire::kNavalHit, t->netId, TestHit(p, me, pct * t->hostMax, 0x7E5A0000u + (++n_test)), "test hit sent to the host", nowUs);
                sdk::naval::pvp::NoteTestHit(t->netId);   // 2026-12-07 S-capture run 1: else the plunder rule saw no hit of ours
            }
        }
    }
    // [Dev] NavalAiHitSec (host): the nearest streamed AI ship hits each partner's ghost every N s, 3 % of its max hull
    if (const int sec = Cfg().devNavalAiHitSec; sec > 0 && host) {
        if (!g_navAiTestUs) g_navAiTestUs = nowUs;
        if (nowUs - g_navAiTestUs >= (uint64_t)sec * 1000000) {
            g_navAiTestUs = nowUs;
            for (uint8_t peer = 1; peer < net::kMaxPeers; ++peer) {
                void* ghost = peership::GhostEntity(peer);
                float gp[3], gq[4], gmax = -1.0f;
                if (!ghost || !sdk::naval::ship::Pose(ghost, gp, gq) || !peership::GhostHull(peer, nullptr, &gmax)) continue;
                const HostShip* a = nullptr; float best = 1000.0f * 1000.0f, ap[3] = {};
                for (const HostShip& h : g_host) {
                    float p[3], hq[4];
                    if (!h.used || !sdk::naval::ship::Pose(h.ent, p, hq)) continue;
                    const float d = Planar2(p, gp);
                    if (d < best) { best = d; a = &h; memcpy(ap, p, sizeof(ap)); }
                }
                if (a) SendNaval(peer, wire::kNavalAiHit, a->netId, TestHit(gp, ap, 0.03f * gmax, 0x7E5B0000u + (++n_aiTest)), "ai test hit sent", nowUs);
            }
        }
    }
#endif
}

void NavalStatsLine() {
    const sdk::naval::pvp::NavalStats s = sdk::naval::pvp::GetNavalStats();
    float sh = -1.0f, sm = -1.0f; int sc = -1;
    sdk::naval::pvp::ShipHull(g_selfGcl, g_selfGclOf, &sh, &sm, &sc);
    LOGI("[Stats] naval %s replicaEvents=%u replicaOther=%u toHost=%u aiOnGhost=%u ownDropped=%u dropped=%u | tx=%u txFail=%u rx=%u applied=%u applyFail=%u "
         "noShip=%u noAttacker=%u test=%u aiTest=%u | mirrors=%u mirrorFail=%u maxSets=%u maxFail=%u | self hull %.1f/%.1f | aiGated=%u\n",
         net::IsHost() ? "host" : "guest", s.replicaEvents, s.replicaOther, s.toHost, s.aiOnGhost, s.ownDropped, s.dropped, n_tx, n_txFail, n_rx, n_applied,
         n_applyFail, n_noShip, n_noAttacker, n_test, n_aiTest, g_navMirrors, g_navMirrorFail, g_navMaxSets, g_navMaxFail, sh, sm, n_aiGated);
}

// ---- [Coop] Boarding (phase 5b; docs/v2/design/phase5-naval.md) --------------------------------------------------------
// The boarding player's copy runs the boarding (the engine's start is client-local). Each copy reads the boarded state
// (statechart idx 49) of the ships it syncs: a boarding of a bound hull on the guest stops its drive and hull mirror and
// tells the host, which keeps its crippled ship (engine/naval KeepCrippled) until the outcome; the outcome (4 sink, 1 the
// ship gone, 0 none) goes to the other copy, which applies it through the engine's own routes (the sink event, the
// spawning request's release). A boarding on the host goes the same way to the guest.
uint32_t b_tx = 0, b_rx = 0, b_starts = 0, b_overs = 0, b_applied = 0, b_test = 0;
uint64_t g_boardTestUs = 0, g_boardTestOffUs = 0; uint32_t g_boardTestId = 0;
uint32_t g_localBoardId = 0; uint64_t g_localBoardUs = 0;   // [Coop] SharedRewards: our copy's boarding (LocalBoardingNetId)

void SendBoard(uint8_t peer, uint32_t netId, uint8_t phase, uint8_t outcome, const char* what) {
    net::Event e; e.type = wire::kBoard; e.netId = netId; e.len = 2; e.data[0] = phase; e.data[1] = outcome;
    const bool ok = net::PostEvent(peer, e);
    if (ok) ++b_tx;
    LOGI("[Board] %s %08X phase %u outcome %u ok %d host %llu us\n", what, netId, phase, outcome, ok ? 1 : 0, (unsigned long long)net::HostNowUs());
}

void OnBoard(const net::InEvent& in) {
    if (in.ev.type != wire::kBoard || in.ev.len < 2 || !Cfg().boarding) return;
    const uint8_t phase = in.ev.data[0], outcome = in.ev.data[1];
    ++b_rx;
    if (net::IsHost()) {
        HostShip* h = nullptr;
        for (HostShip& x : g_host) if (x.used && x.netId == in.ev.netId) { h = &x; break; }
        if (!h) { LOGW("[Board] guest boarding message for %08X: no such ship here\n", in.ev.netId); return; }
        bool ok = true;
        if (phase == 1) {
            // S-board run 2: the host's crippled ship sank on its own 10.7 s after the cripple (the crew update's timer,
            // GcLShip+0x6B8, 0x12251ED) while the guest boarded it; the guest's copy, reading Boarded, did not time out.
            // So the host's ship reads Boarded too (the sub-chart's own start event) until the outcome.
            h->boardPeer = (uint8_t)(in.peer + 1); ++b_starts;
            ok = sdk::naval::rules::PostBoard(h->gcl, h->ent, true);
        }
        if (phase == 2) {
            ++b_overs;   // boardPeer stays until the ship sinks or goes (BoardTick), so our own Boarded read is not "host boards"
            if (outcome == 4) ok = sdk::naval::rules::PostSink(h->gcl, h->ent);
            else if (outcome == 1) ok = sdk::naval::rules::Despawn(h->ent);
            else { sdk::naval::rules::PostBoard(h->gcl, h->ent, false); h->boardPeer = 0; h->boardCancelUs = clock::NowUs(); }
            if (outcome) ++b_applied;
        }
        LOGI("[Board] guest %u boarding of host ship %08X: phase %u outcome %u applied %d state %02X host %llu us\n", in.peer, in.ev.netId, phase, outcome,
             ok ? 1 : 0, sdk::naval::rules::States(h->gcl, h->ent), (unsigned long long)net::HostNowUs());
    } else {
        if (in.peer != 0) return;   // review 2026-12-05 (F1): outcomes come from the host; a relayed guest's would sink our copy
        Bound* b = ById(in.ev.netId);
        bool ok = true;
        if (phase == 2 && b && b->ent && !b->boarding) {
            if (outcome == 4) ok = sdk::naval::rules::PostSink(b->gcl, b->ent);
            else if (outcome == 1) ok = b->ours ? (sdk::naval::rules::RemoveHull(b->ent, true, "boarded replay", clock::NowUs()), true) : sdk::naval::rules::Despawn(b->ent);
            if (outcome) ++b_applied;
        }
        if (phase == 1) ++b_starts; else ++b_overs;
        LOGI("[Board] host boarding of %08X: phase %u outcome %u applied %d (bound %p) host %llu us\n", in.ev.netId, phase, outcome, ok ? 1 : 0,
             b ? b->ent : nullptr, (unsigned long long)net::HostNowUs());
    }
}

uint8_t Outcome(uint32_t st, bool gone) { return gone ? 1 : (st & (sdk::naval::rules::kSinking | sdk::naval::rules::kSunk)) ? 4 : 0; }

void BoardTick(uint64_t nowUs) {
    if (net::IsHost()) {
        for (HostShip& h : g_host) {
            if (!h.used || !h.gcl) continue;
            const uint32_t st = sdk::naval::rules::States(h.gcl, h.ent);
            if (st != h.st) LOGI("[Board] host ship %08X state %02X -> %02X host %llu us\n", h.netId, h.st, st, (unsigned long long)net::HostNowUs());
            h.st = st;
            const bool ended = !(st & sdk::naval::rules::kBoarded) || (st & (sdk::naval::rules::kSinking | sdk::naval::rules::kSunk));
            if (h.boardPeer && (st & (sdk::naval::rules::kSinking | sdk::naval::rules::kSunk))) h.boardPeer = 0;   // the guest's boarding is decided
            // review 2026-12-05 (S5): the boarding guest left (link down 10 s): its outcome never comes, so the boarding ends
            // here as a cancel (outcome 0's own path) instead of holding the ship Boarded for the rest of the session
            if (h.boardPeer && !net::PeerLive((uint8_t)(h.boardPeer - 1))) {
                if (!h.boardPeerDownUs) h.boardPeerDownUs = nowUs;
                else if (nowUs - h.boardPeerDownUs >= 10000000) {
                    const bool ok = sdk::naval::rules::PostBoard(h.gcl, h.ent, false);
                    LOGW("[Board] guest %u left while boarding host ship %08X: boarding cancelled (exit posted %d) host %llu us\n", h.boardPeer - 1, h.netId,
                         ok ? 1 : 0, (unsigned long long)net::HostNowUs());
                    h.boardPeer = 0; h.boardPeerDownUs = 0; h.boardCancelUs = nowUs;
                    continue;   // st predates the exit: this tick's read must not start a "host boards"
                }
            } else h.boardPeerDownUs = 0;
            // review 2026-12-05 (second pass): after a cancel the exit lands later; until Boarded clears this is no boarding of ours
            if (h.boardCancelUs && (!(st & sdk::naval::rules::kBoarded) || nowUs - h.boardCancelUs >= 30000000)) h.boardCancelUs = 0;
            if ((st & sdk::naval::rules::kBoarded) && !ended && !h.localBoard && !h.boardPeer && !h.boardCancelUs) { h.localBoard = true; h.overPending = false; SendBoard(net::kAllPeers, h.netId, 1, 0, "host boards"); }
            if (h.localBoard) { g_localBoardId = h.netId; g_localBoardUs = nowUs; }
            // the end: idx 49 cleared, or the ship sinking / sunk (S-board run 2: the end event left idx 49 set beside Sinking)
            if (h.localBoard && ended && !h.overPending) { h.overPending = true; h.overUs = nowUs; }
            if (h.localBoard && h.overPending && nowUs - h.overUs >= 2000000) {
                h.localBoard = false; h.overPending = false;
                SendBoard(net::kAllPeers, h.netId, 2, Outcome(st, !sdk::naval::ship::IsShip(h.ent)), "host boarding over");
            }
        }
        return;
    }
    for (Bound& b : g_b) {
        if (!b.used) continue;
        if (b.boarding && (!b.ent || !sdk::naval::ship::IsShip(b.ent))) {   // the ship left our world while we boarded it
            b.boarding = false; b.overPending = false;
            SendBoard(0, b.netId, 2, 1, "guest boarding over");
            continue;
        }
        if (!b.ent || !b.gcl) continue;
        const uint32_t st = sdk::naval::rules::States(b.gcl, b.ent);
        if (st != b.st) LOGI("[Board] bound ship %08X state %02X -> %02X host %llu us\n", b.netId, b.st, st, (unsigned long long)net::HostNowUs());
        b.st = st;
        const bool ended = !(st & sdk::naval::rules::kBoarded) || (st & (sdk::naval::rules::kSinking | sdk::naval::rules::kSunk));
        if ((st & sdk::naval::rules::kBoarded) && !ended && !b.boarding) {   // we board it: our copy runs it until the outcome
            b.boarding = true; b.overPending = false;
            if (b.driveOff) { sdk::naval::ship::DriveRestore(b.ent, b.comp, b.saved); b.driveOff = false; }
            sdk::naval::pvp::SetReplica((int)(&b - g_b), nullptr, nullptr, 0);
            SendBoard(0, b.netId, 1, 0, "guest boards");
        }
        if (b.boarding) { g_localBoardId = b.netId; g_localBoardUs = nowUs; }
        if (b.boarding && ended && !b.overPending) { b.overPending = true; b.overUs = nowUs; }
        if (b.boarding && b.overPending && nowUs - b.overUs >= 2000000) {
            b.boarding = false; b.overPending = false;
            SendBoard(0, b.netId, 2, Outcome(st, false), "guest boarding over");
            if (!(st & (sdk::naval::rules::kSinking | sdk::naval::rules::kSunk))) {   // nothing decided: the host's ship again
                b.driveOff = sdk::naval::ship::DriveOff(b.ent, &b.comp, &b.saved);
                if (b.gcl) sdk::naval::pvp::SetReplica((int)(&b - g_b), b.gcl, b.ent, b.netId);
            }
        }
    }
#ifdef AC4COOP_DEVTOOLS
    // [Dev] BoardTestSec (guest): N s after a bound hull reads crippled, post the boarding sub-chart's 48 -> 49 on it (the
    // BoardingPhase event, no battle), 20 s later 49 -> 48 and the sink event (a sink outcome): the plumbing, not a fight
    if (const int sec = Cfg().devBoardTestSec; sec > 0) {
        if (!g_boardTestId) {
            for (Bound& b : g_b) if (b.used && b.ent && b.gcl && (b.st & sdk::naval::rules::kCrippled)) {
                if (!g_boardTestUs) g_boardTestUs = nowUs;
                if (nowUs - g_boardTestUs >= (uint64_t)sec * 1000000) {
                    g_boardTestId = b.netId; g_boardTestOffUs = nowUs + 20000000; ++b_test;
                    LOGI("[Board] dev test: boarding %08X (state %02X) on: %d host %llu us\n", b.netId, b.st, sdk::naval::rules::PostBoard(b.gcl, b.ent, true) ? 1 : 0,
                         (unsigned long long)net::HostNowUs());
                }
                break;
            }
        } else if (g_boardTestOffUs && nowUs >= g_boardTestOffUs) {
            g_boardTestOffUs = 0;
            Bound* b = ById(g_boardTestId);
            if (b && b->ent && b->gcl) {
                const bool off = sdk::naval::rules::PostBoard(b->gcl, b->ent, false), sink = sdk::naval::rules::PostSink(b->gcl, b->ent);
                LOGI("[Board] dev test: boarding %08X off %d sink %d host %llu us\n", b->netId, off ? 1 : 0, sink ? 1 : 0, (unsigned long long)net::HostNowUs());
            }
        }
    }
#endif
}

uint64_t g_lastStreamUs = 0, g_lastBindUs = 0;

void HostJitter(uint64_t nowUs) {   // A1 control, every frame
    static uint64_t s_prevTick = 0;
    const uint64_t prev = s_prevTick; s_prevTick = nowUs;
    for (HostShip& h : g_host) {
        if (!h.used || !sdk::naval::ship::IsShip(h.ent)) continue;
        float a[3], q[4];
        if (!sdk::naval::ship::Pose(h.ent, a, q)) continue;
        bool over = false; float st = 0;
        if (JitStep(h.nat, a, nowUs, &over, &st)) { ++h_natFrames; if (over) ++h_natOver; }
        if (prev && JitStep(h.natP, a, prev, &over, &st)) { ++h_natPFrames; if (over) ++h_natPOver; }
    }
}

void Tick(void*, uint64_t nowUs) {
    const uint32_t gen = tick::WorldGen();
    if (gen != g_gen) {   // a reload freed every hull
        g_gen = gen;
        sdk::naval::ship::ClearAllSails();
        for (Bound& b : g_b) b.sailComp = 0;
        // review 2026-12-05 (S2): a reload on our side is no outcome of the boarding: the host cancels it (outcome 0), where
        // BoardTick's ship-left path would have sent 1 (the host despawns its ship)
        for (Bound& b : g_b) if (b.used && b.boarding) {   // an outcome already due (overPending: e.g. sinking) is still sent
            const uint8_t out = b.overPending ? Outcome(b.st, false) : 0;
            b.boarding = false; b.overPending = false;
            if (Cfg().naval && Cfg().boarding) SendBoard(0, b.netId, 2, out, "guest boarding over (reload)");
        }
        for (Bound& b : g_b) { sdk::naval::ship::Untrack(b.ent); sdk::naval::ship::Untrack(b.res); }
        for (Bound& b : g_b) { b.ent = nullptr; b.res = nullptr; b.ours = false; b.driveOff = false; b.buf.Clear(); b.gcl = nullptr; b.localKnown = false; b.tried = false;
                               if (b.parked) { b.parked = false; b.used = false; } b.pairLogged = false; b.cripPosted = false; }
        for (int i = 0; i < sdk::naval::pvp::kSlots && i < kMax; ++i) sdk::naval::pvp::SetReplica(i, nullptr, nullptr, 0);
        g_selfGcl = nullptr; g_selfGclOf = nullptr; sdk::naval::pvp::SetSelfGcl(nullptr);
    }
    if (Cfg().shipReplay && !net::IsHost()) sdk::spawn::Tick(nowUs);   // once per frame (also ticked by sync/owned)
    if (Cfg().shipLook) PumpLooks();
    // the guest declines its own naval spawns only while it is linked and in world (engine threads read this)
    g_declineOn.store(!net::IsHost() && !Cfg().guestShipTraffic && net::LivePeers() > 0 && tick::InWorld() ? 1 : 0, std::memory_order_release);
    if (net::LivePeers() == 0 || !sdk::world::CurrentWorld()) return;
    if (net::IsHost()) {
        if (nowUs - g_lastStreamUs >= kStreamUs) { g_lastStreamUs = nowUs; g_lastStreamTickUs = nowUs; HostTick(nowUs); }
        HostJitter(nowUs);
    } else {
        if (nowUs - g_lastBindUs >= kBindUs) { g_lastBindUs = nowUs; Bind(); Expire(); }
        Drive(nowUs);
    }
    sdk::naval::rules::ProbeTick(nowUs);   // crash 0x00539D6E: the bodies left near a hull we removed
    if (Cfg().naval && Cfg().boarding) BoardTick(nowUs);
    if (Cfg().naval) {
        NavalTick(nowUs);
        static uint64_t s_navStatsUs = 0;
        if (nowUs - s_navStatsUs >= kStatsUs) { s_navStatsUs = nowUs; NavalStatsLine(); }
    }
    Track(nowUs);
    Stats(nowUs);
}

}  // namespace

uint32_t LocalBoardingNetId(uint64_t nowUs) {
    return g_localBoardId && nowUs - g_localBoardUs <= 30000000 ? g_localBoardId : 0;
}

float HostMaxHull(uint32_t netId) {
    const Bound* b = netId ? ById(netId) : nullptr;
    return b ? b->hostMax : 0.0f;
}

void Init() {
    if (!Cfg().aiShips) return;
    net::OnRecordKind(wire::kShip, &OnShip);
    net::OnEventType(wire::kShipGone, &OnGone);
    if (Cfg().shipLook) {
        net::OnRecordKind(wire::kShipLook, &OnLook);
        if (sdk::spawn::EnableLookCapture()) LOGI("[ShipLook] on (%d): every AI ship build's template and row selection read at 0x0046D8E0\n", Cfg().shipLook);
        else LOGE("[ShipLook] build detour refused (0x0046D8E0 differs): no ship looks\n");
    }
    if (Cfg().shipDamage) { net::OnRecordKind(wire::kShipDamage, &OnDamage); LOGI("[ShipDamage] on (%d)\n", Cfg().shipDamage); }
    if (Cfg().shipCripple && !(Cfg().naval && Cfg().boarding)) LOGW("[Naval] ShipCripple needs Naval=1 and Boarding=1 (the statechart reads): off in effect\n");
    if (Cfg().shipReentry) LOGI("[Ship] reentry on: park %d s\n", Cfg().shipReentryParkSec);
    if (!sdk::spawn::keys::Install()) LOGW("[Ship] spawn hooks refused: the guest cannot decline its own naval traffic\n");
    sdk::spawn::keys::SetNavalDecline(&g_declineOn);
    if (Cfg().shipReplay && !sdk::spawn::Install()) LOGE("[Ship] spawnlib hooks refused: no ship replay\n");
    if (Cfg().shipReplay && sdk::naval::ship::InstallDtorProbe()) LOGI("[Ship] dtor probe on (DevTools)\n");
    if (Cfg().propCacheGuard) {
        if (sdk::naval::rules::InstallPropCacheGuard()) LOGI("[Ship] prop cache guard on (0x013EE7A0 release and 0x013F8850 set: the +0xB0 component is resolved again on each state-4 call)\n");
        else LOGE("[Ship] prop cache guard refused\n");
    }
    if (Cfg().navNullGuard) {
        if (sdk::naval::rules::InstallNavNullGuard()) LOGI("[Ship] nav null guard on (0x01A64AD0: returns 0 while SSrvNavigation +0xEC is null)\n");
        else LOGE("[Ship] nav null guard refused\n");
    }
    if (Cfg().clientLookupGuard) {
        if (sdk::spawn::keys::InstallLookupGuard()) LOGI("[Ship] client lookup guard on (0x005BC9D0: a request with no entity handle is skipped)\n");
        else LOGE("[Ship] client lookup guard refused\n");
    }
    if (Cfg().naval) {
        if (!Cfg().peerShip) LOGW("[Naval] needs PeerShip=1 (the partner's ghost is the attacker on the host's copy): hits on AI ships will not apply\n");
        if (sdk::naval::rules::InstallKeepCrippled()) LOGI("[Naval] crippled ships within 1000 m of a partner's ship are kept (0x01205379)\n");
        else LOGE("[Naval] crippled-ship sink call refused: a ship crippled far from us sinks here\n");
        if (sdk::naval::pvp::InstallOnce()) LOGI("[Naval] on: the host owns its AI ships' hulls (ship damage handler 0x012295A0, hull setter 0x012279B0)\n");
        else LOGE("[Naval] ship damage handler detour refused: no naval hits\n");
        net::OnEventType(wire::kNavalHit, &OnNaval);
        net::OnEventType(wire::kNavalAiHit, &OnNaval);
        if (Cfg().boarding) {
            if (sdk::naval::rules::InitStates()) LOGI("[Board] on: boardings and their outcomes cross copies (statechart idx 49 / 93 / 94 / 95)\n");
            else LOGE("[Board] the ship statechart descriptors do not match: no boarding sync\n");
            net::OnEventType(wire::kBoard, &OnBoard);
        }
    } else if (Cfg().boarding) {
        LOGW("[Board] needs Naval=1: off\n");
    }
    tick::Register("ships", 240, &Tick);
    LOGI("[Ship] on (AiShipDelayMs %d, ShipSyncRadiusM %d, GuestShipTraffic %d, ShipReplay %d)\n", Cfg().aiShipDelayMs, Cfg().shipSyncRadiusM,
         Cfg().guestShipTraffic, Cfg().shipReplay);
}

uint32_t NetIdOfHull(void* ent) {
    if (!ent) return 0;
    if (net::IsHost()) { for (const HostShip& h : g_host) if (h.used && h.ent == ent) return h.netId; return 0; }
    for (const Bound& b : g_b) if (b.used && b.ent == ent) return b.netId;
    return 0;
}

void* HullOfNetId(uint32_t netId) {
    if (!netId) return nullptr;
    if (net::IsHost()) { for (const HostShip& h : g_host) if (h.used && h.netId == netId) return h.ent; return nullptr; }
    for (const Bound& b : g_b) if (b.used && b.netId == netId && b.ent && b.gen == tick::WorldGen()) return b.ent;
    return nullptr;
}

// [Coop] SinkDrops: the same mapping by the ship's GcLShip (game tick: sdk::naval::ship::Logic walks the entity)
uint32_t NetIdOfLogic(void* gcl) {
    if (!gcl) return 0;
    if (net::IsHost()) {
        for (const HostShip& h : g_host) if (h.used && h.ent && (h.gcl == gcl || (!h.gcl && sdk::naval::ship::Logic(h.ent) == gcl))) return h.netId;
        return 0;
    }
    for (const Bound& b : g_b) if (b.used && b.ent && b.gen == tick::WorldGen() && (b.gcl == gcl || (!b.gcl && sdk::naval::ship::Logic(b.ent) == gcl))) return b.netId;
    return 0;
}

void* LogicOfNetId(uint32_t netId) {
    void* ent = HullOfNetId(netId);
    if (!ent || !sdk::naval::ship::IsShip(ent)) return nullptr;
    if (net::IsHost()) { for (const HostShip& h : g_host) if (h.used && h.netId == netId && h.gcl) return h.gcl; }
    else { for (const Bound& b : g_b) if (b.used && b.netId == netId && b.gcl) return b.gcl; }
    return sdk::naval::ship::Logic(ent);
}

}  // namespace v2::ships

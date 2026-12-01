// sync/shipfire (shipfire.h).
#include "shipfire.h"
#include "kinds.h"
#include "peership.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/pvp.h"
#include "../engine/ship.h"
#include "../engine/shipfire.h"
#include "../net/net.h"

namespace v2::shipfire {
namespace {

constexpr uint64_t kStatsUs = 5000000;

struct In { uint8_t peer; engine::shipfire::Shot s; };
In       g_in[16]; int g_inN = 0;
uint64_t g_lastStatsUs = 0, g_testUs = 0;
int      g_testSide = 0;
uint32_t s_tx = 0, s_txFail = 0, s_rx = 0, s_fired = 0, s_noGhost = 0, s_test = 0, s_testFail = 0;

void OnShot(const net::InEvent& in) {
    if (in.ev.type != wire::kShipFire || in.peer >= net::kMaxPeers) return;
    net::Reader r(in.ev.data, in.ev.len);
    engine::shipfire::Shot s;
    s.side = (int32_t)r.U32(); s.kind = (int32_t)r.U32(); s.mode = (int32_t)r.U32(); s.force = (int32_t)r.U32(); s.flag = (int32_t)r.U32();
    if (!r.ok()) return;
    ++s_rx;
    if (g_inN < 16) g_in[g_inN++] = In{ in.peer, s };
}

void Tick(void*, uint64_t nowUs) {
    void* mine = engine::ship::PlayerShip();
    engine::shipfire::SetOwn(mine);
    for (int p = 0; p < 4 && p < net::kMaxPeers; ++p) engine::shipfire::SetGhost(p, p == net::SelfId() ? nullptr : peership::GhostEntity((unsigned char)p));
    // our own broadsides -> every peer
    engine::shipfire::Shot s;
    while (engine::shipfire::TakeShot(&s)) {
        net::Event e; e.type = wire::kShipFire; e.netId = 0;
        net::Writer w(e.data, sizeof(e.data));
        w.U32((uint32_t)s.side); w.U32((uint32_t)s.kind); w.U32((uint32_t)s.mode); w.U32((uint32_t)s.force); w.U32((uint32_t)s.flag);
        e.len = (uint8_t)w.size();
        const bool ok = net::LivePeers() > 0 && net::PostEvent(0xFE, e);
        if (ok) ++s_tx; else ++s_txFail;
        LOGI("[ShipFire] our broadside side %d (kind %d mode %d force %d flag %d) sent %d host %llu us\n", s.side, s.kind, s.mode, s.force,
             s.flag, ok ? 1 : 0, (unsigned long long)net::HostNowUs());
    }
    // the partners' broadsides -> their ghosts
    for (int i = 0; i < g_inN; ++i) {
        void* ghost = peership::GhostEntity(g_in[i].peer);
        const uint32_t before = engine::shipfire::GhostFired(g_in[i].peer);
        const bool ok = ghost && engine::shipfire::Fire(ghost, g_in[i].s.side, g_in[i].s.force);
        if (ok) ++s_fired; else ++s_noGhost;
        LOGI("[ShipFire] peer %u broadside side %d: ghost %p ordered %d (ghost signals %u) host %llu us\n", g_in[i].peer, g_in[i].s.side, ghost,
             ok ? 1 : 0, before, (unsigned long long)net::HostNowUs());
    }
    g_inN = 0;
#ifdef AC4COOP_DEVTOOLS
    if (const int sec = Cfg().devShipFireTestSec; sec > 0 && mine && net::LivePeers() > 0) {
        if (!g_testUs) g_testUs = nowUs;
        if (nowUs - g_testUs >= (uint64_t)sec * 1000000) {
            g_testUs = nowUs;
            const int side = g_testSide; g_testSide = (g_testSide + 1) % 4;
            const bool ok = engine::shipfire::Fire(mine, side, 0);
            if (ok) ++s_test; else ++s_testFail;
            LOGI("[ShipFire] dev test: our Jackdaw ordered to fire side %d ok %d host %llu us\n", side, ok ? 1 : 0, (unsigned long long)net::HostNowUs());
        }
    }
#endif
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        const engine::shipfire::Stats st = engine::shipfire::GetStats();
        uint32_t gf = 0;
        int ghosts = 0;   // partners' ghosts here (two players: 0 or 1, as the old "the other peer's ghost" flag)
        for (int p = 0; p < 4; ++p) gf += engine::shipfire::GhostFired(p);
        for (int p = 0; p < net::kMaxPeers; ++p) if (p != net::SelfId() && peership::GhostEntity((unsigned char)p)) ++ghosts;
        LOGI("[Stats] shipfire calls=%u own=%u ghostSignals=%u ringDrop=%u tx=%u txFail=%u rx=%u ordered=%u noGhost=%u test=%u testFail=%u "
             "ghostHitsDropped=%u ghost=%d host %llu us\n", st.calls, st.own, gf, st.dropped, s_tx, s_txFail, s_rx, s_fired, s_noGhost, s_test,
             s_testFail, engine::pvp::GhostShotsDropped(), ghosts,
             (unsigned long long)net::HostNowUs());
    }
}

}  // namespace

void Init() {
    if (!Cfg().peerShipFire) return;
    if (!Cfg().peerShip) { LOGW("[ShipFire] PeerShipFire needs PeerShip: off\n"); return; }
    if (!engine::shipfire::Install()) { LOGE("[ShipFire] fire signal detour refused: off\n"); return; }
    engine::pvp::SetGhostShotDrop(true);
    net::OnEventType(wire::kShipFire, &OnShot);
    tick::Register("shipfire", 246, &Tick);   // after peership (245): this tick's ghosts
    LOGI("[ShipFire] on: our broadsides go to the partner, whose ghost of our Jackdaw fires them (signal 0x018FC890, order 0x011D4A50)\n");
}

}  // namespace v2::shipfire

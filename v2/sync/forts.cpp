// sync/forts (forts.h).
#include "forts.h"
#include "kinds.h"
#include "peership.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/fort.h"
#include "../engine/ship.h"
#include "../net/net.h"

#include <cmath>
#include <cstring>

namespace v2::forts {
namespace {

constexpr uint64_t kStatsUs = 5000000;
struct In { uint8_t peer; engine::fort::TowerHit h; };
In       g_in[32]; int g_inN = 0;
uint32_t s_tx = 0, s_txFail = 0, s_rx = 0, s_replayed = 0, s_replayFail = 0, s_noGhost = 0, s_test = 0;
uint64_t g_lastStatsUs = 0, g_testUs = 0;

void Write(net::Writer& w, const engine::fort::TowerHit& h) {
    for (float f : h.towerPos) w.F32(f);
    for (float f : h.pos) w.F32(f);
    for (float f : h.dir) w.F32(f);
    w.F32(h.damage); w.U8((uint8_t)h.ammo); w.U8(h.flag); w.U32(h.volley);
}

void OnHit(const net::InEvent& in) {
    if (in.ev.type != wire::kFortHit || !Cfg().forts) return;
    net::Reader r(in.ev.data, in.ev.len);
    In x{}; x.peer = in.peer;
    for (float& f : x.h.towerPos) f = r.F32();
    for (float& f : x.h.pos) f = r.F32();
    for (float& f : x.h.dir) f = r.F32();
    x.h.damage = r.F32(); x.h.ammo = r.U8(); x.h.flag = r.U8(); x.h.volley = r.U32();
    if (!r.ok()) return;
    ++s_rx;
    if (g_inN < 32) g_in[g_inN++] = x;
}

void Send(const engine::fort::TowerHit& h, const char* what) {
    net::Event e; e.type = wire::kFortHit; e.netId = 0;
    net::Writer w(e.data, sizeof(e.data));
    Write(w, h);
    e.len = (uint8_t)w.size();
    const bool ok = net::PostEvent(net::kAllPeers, e);
    if (ok) ++s_tx; else ++s_txFail;
    LOGI("[Fort] %s: tower at %.1f %.1f %.1f damage %.2f ammo %u volley %08X ok %d host %llu us\n", what, h.towerPos[0], h.towerPos[1], h.towerPos[2],
         h.damage, h.ammo, h.volley, ok ? 1 : 0, (unsigned long long)net::HostNowUs());
}

void Tick(void*, uint64_t nowUs) {
    void* mine = engine::ship::PlayerShip();
    engine::fort::SetSelf(mine);
    engine::fort::TowerHit h{};
    while (engine::fort::TakeHit(&h)) Send(h, "hit sent");
    for (int i = 0; i < g_inN; ++i) {
        const In& x = g_in[i];
        void* attacker = peership::GhostEntity(x.peer);   // our ghost of the shooter's Jackdaw
        if (!attacker) { ++s_noGhost; LOGW("[Fort] hit from peer %u: no ghost of its Jackdaw here, not replayed\n", x.peer); continue; }
        float before = -1.0f;
        const bool ok = engine::fort::Replay(x.h, attacker, &before);
        if (ok) ++s_replayed; else ++s_replayFail;
        LOGI("[Fort] hit replayed from peer %u: tower at %.1f %.1f %.1f damage %.2f volley %08X ok %d health before %.2f host %llu us\n", x.peer,
             x.h.towerPos[0], x.h.towerPos[1], x.h.towerPos[2], x.h.damage, x.h.volley, ok ? 1 : 0, before, (unsigned long long)net::HostNowUs());
    }
    g_inN = 0;
#ifdef AC4COOP_DEVTOOLS
    // [Dev] FortTestHitSec: the host posts a DamageTower hit (10 % of max) by its own Jackdaw on the newest tower its
    // handler saw within 1 km, every N s: the detour captures it as ours and the partner must replay it (S-fort)
    if (const int sec = Cfg().devFortTestHitSec; sec > 0 && net::IsHost() && mine && net::LivePeers() > 0) {
        if (!g_testUs) g_testUs = nowUs;
        if (nowUs - g_testUs >= (uint64_t)sec * 1000000) {
            g_testUs = nowUs;
            void* towers[16]; const int n = engine::fort::KnownTowers(towers, 16);
            float mp[3], mq[4];
            for (int k = 0; k < n && engine::ship::Pose(mine, mp, mq); ++k) {
                void* te = engine::fort::TowerEntity(towers[k]);
                float mx = -1.0f; const float hp = engine::fort::Health(towers[k], &mx);
                engine::fort::TowerHit t{};
                if (!te || hp <= 0.0f || mx <= 0.0f) continue;
                HookMath::Transform m;
                if (!engine::ship::EntityMatrix(te, &m)) continue;
                const float dx = m.M41 - mp[0], dy = m.M42 - mp[1];
                if (dx * dx + dy * dy > 1000000.0f) continue;
                t.towerPos[0] = m.M41; t.towerPos[1] = m.M42; t.towerPos[2] = m.M43;
                memcpy(t.pos, t.towerPos, sizeof(t.pos));
                const float l = sqrtf(dx * dx + dy * dy);
                t.dir[0] = l > 0.5f ? dx / l : 0.0f; t.dir[1] = l > 0.5f ? dy / l : 0.0f;
                t.damage = 0.1f * mx; t.ammo = 0; t.volley = 0x7E5C0000u + (++s_test);
                const bool ok = engine::fort::Post(te, mine, t);
                LOGI("[Fort] dev test hit on tower %p (health %.2f / %.2f) ok %d host %llu us\n", towers[k], hp, mx, ok ? 1 : 0, (unsigned long long)net::HostNowUs());
                break;
            }
        }
    }
#endif
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        const engine::fort::Stats s = engine::fort::GetStats();
        void* towers[16]; const int n = engine::fort::KnownTowers(towers, 16);
        LOGI("[Stats] forts handled=%u captured=%u dropped=%u tx=%u txFail=%u rx=%u replayed=%u replayFail=%u noGhost=%u test=%u towers=%d\n", s.handled,
             s.captured, s.dropped, s_tx, s_txFail, s_rx, s_replayed, s_replayFail, s_noGhost, s_test, n);
        for (int k = 0; k < n && k < 4; ++k) {
            float mx = -1.0f; const float hp = engine::fort::Health(towers[k], &mx);
            HookMath::Transform m;
            if (engine::ship::EntityMatrix(engine::fort::TowerEntity(towers[k]), &m))
                LOGI("[Fort] track tower at %.1f %.1f %.1f health %.2f / %.2f host %llu us\n", m.M41, m.M42, m.M43, hp, mx, (unsigned long long)net::HostNowUs());
        }
    }
}

}  // namespace

void Init() {
    if (!Cfg().forts) return;
    if (!Cfg().peerShip) LOGW("[Fort] needs PeerShip=1 (the partner's ghost is the attacker of a replayed hit)\n");
    if (engine::fort::Install()) LOGI("[Fort] on: tower hits cross copies (NavalFortEvent handler 0x017FA3D0)\n");
    else { LOGE("[Fort] tower handler detour refused: off\n"); return; }
    net::OnEventType(wire::kFortHit, &OnHit);
    tick::Register("forts", 247, &Tick);
}

}  // namespace v2::forts

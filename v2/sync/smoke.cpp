#include "smoke.h"
#include "avatar.h"
#include "kinds.h"
#include "owned.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../sdk/entity.h"
#include "../sdk/combat.h"
#include "../sdk/world.h"
#include "../net/net.h"

#include <cmath>

namespace v2::smoke {
namespace {

constexpr uint32_t kLineCap = 600;
constexpr uint64_t kStatsUs = 5000000;
uint32_t s_lines = 0, s_ours = 0, s_others = 0, s_tx = 0, s_rx = 0, s_replayed = 0, s_replayFail = 0;
uint32_t s_dazeOwn = 0, s_dazeReplica = 0, s_dazeOther = 0;
uint64_t g_lastStatsUs = 0;
bool s_sync = false;   // SmokeSync on; false in [Dev] SmokeWatch's watch-only mode (nothing sent or replayed)

void OnSmoke(const net::InEvent& in) {
    net::Reader rd(in.ev.data, in.ev.len);
    float p[3] = { rd.F32(), rd.F32(), rd.F32() };
    if (!rd.ok()) return;
    ++s_rx;
    void* me = sdk::world::LocalPlayerEntity();
    void* pup = avatar::PuppetEntity(in.peer);
    void* via = pup ? pup : me;
    void* r = via ? sdk::combat::smoke::Spawn(via, p) : nullptr;
    if (r) ++s_replayed; else ++s_replayFail;
    float pp[3] = {};
    const bool havePup = pup && sdk::entity::Position(pup, pp);
    if (s_lines < kLineCap) {
        ++s_lines;
        LOGI("[Smoke] replay from peer %u at %.2f %.2f %.2f via %s -> smoke %p (puppet %.1f m away) host %llu us\n", in.peer, p[0], p[1], p[2],
             pup ? "puppet" : "player", r, havePup ? sqrtf((pp[0] - p[0]) * (pp[0] - p[0]) + (pp[1] - p[1]) * (pp[1] - p[1])) : -1.0f,
             (unsigned long long)net::HostNowUs());
    }
}

void Tick(void*, uint64_t nowUs) {
    void* me = sdk::world::LocalPlayerEntity();
    sdk::combat::smoke::Throw t[8];
    const int n = sdk::combat::smoke::Drain(t, 8);
    for (int i = 0; i < n; ++i) {
        const bool ours = me && t[i].thrower == me;
        if (!ours) {
            ++s_others;
            if (s_lines < kLineCap) { ++s_lines; LOGI("[Smoke] spawn by %p (not our player) at %.2f %.2f %.2f: not sent host %llu us\n", t[i].thrower, t[i].pos[0], t[i].pos[1], t[i].pos[2], (unsigned long long)net::HostNowUs()); }
            continue;
        }
        ++s_ours;
        net::Event ev; ev.type = wire::kSmoke; ev.netId = 0;
        net::Writer w(ev.data, sizeof(ev.data));
        w.F32(t[i].pos[0]); w.F32(t[i].pos[1]); w.F32(t[i].pos[2]);
        ev.len = (uint8_t)w.size();
        const bool sent = s_sync && net::PostEvent(net::kAllPeers, ev);
        if (sent) ++s_tx;
        if (s_lines < kLineCap) { ++s_lines; LOGI("[Smoke] ours at %.2f %.2f %.2f smoke %p sent %d host %llu us\n", t[i].pos[0], t[i].pos[1], t[i].pos[2], t[i].smoke, sent ? 1 : 0, (unsigned long long)net::HostNowUs()); }
    }
    sdk::combat::smoke::Daze d[16];
    const int nd = sdk::combat::smoke::DrainDazes(d, 16);
    for (int i = 0; i < nd; ++i) {
        bool own = false;
        const uint32_t id = d[i].victim ? owned::NetIdOf(d[i].victim, &own) : 0;
        const char* who = !id ? "unsynced" : own ? "ours" : "replica";
        if (!id) ++s_dazeOther; else if (own) ++s_dazeOwn; else ++s_dazeReplica;
        if (s_lines < kLineCap) { ++s_lines; LOGI("[Smoke] daze body %p netId %08X (%s) host %llu us smoke %p\n", d[i].victim, id, who, (unsigned long long)net::HostNowUs(), d[i].source); }
    }
    if (nowUs - g_lastStatsUs >= kStatsUs && (s_ours || s_rx || s_others || s_dazeOwn || s_dazeReplica || s_dazeOther)) {
        g_lastStatsUs = nowUs;
        LOGI("[Stats] smoke ours=%u others=%u tx=%u rx=%u replayed=%u replayFail=%u spawned=%u daze own=%u replica=%u unsynced=%u\n", s_ours, s_others,
             s_tx, s_rx, s_replayed, s_replayFail, sdk::combat::smoke::Spawned(), s_dazeOwn, s_dazeReplica, s_dazeOther);
    }
}

}  // namespace

void Init() {
    s_sync = Cfg().smokeSync != 0;
    bool watchOnly = false;
#ifdef AC4COOP_DEVTOOLS
    watchOnly = !s_sync && Cfg().devSmokeWatch;   // S-smoke arm 0: see the throws and dazes without syncing them
#endif
    if (!s_sync && !watchOnly) return;
    if (!sdk::combat::smoke::InstallWatch()) { LOGE("[Smoke] spawn watch refused (0x01462DB0 differs): SmokeSync off\n"); return; }
    if (!sdk::combat::smoke::InstallDazeWatch()) LOGW("[Smoke] daze watch refused (0x0163E5E0 differs): no daze lines\n");
    if (s_sync) net::OnEventType(wire::kSmoke, &OnSmoke);
    tick::Register("smoke", 265, &Tick);
    if (s_sync) LOGI("[Smoke] on: our smoke bombs go to every peer and theirs are spawned here (0x01462DB0)\n");
    else LOGI("[Smoke] watch only ([Dev] SmokeWatch=1, SmokeSync=0): throws and dazes are logged, nothing is sent\n");
}

#ifdef AC4COOP_DEVTOOLS
int DevThrow(void* player, float ahead, const float* at) {
    if (!player) return -1;
    float p[3], f[2];
    if (at) { p[0] = at[0]; p[1] = at[1]; p[2] = at[2]; ahead = 0.0f; }
    else if (!sdk::entity::Position(player, p) || !sdk::entity::Facing(player, f)) return -2;
    else { p[0] += f[0] * ahead; p[1] += f[1] * ahead; }
    // As a throw state does it: the spawn with our player as the thrower (0x01462DB0), through the watch, so Tick sends it.
    alignas(16) float v[4] = { p[0], p[1], p[2], 0.0f };
    void* r = ((void*(__cdecl*)(void*, const float*))0x01462DB0)(player, v);
    LOGI("[Smoke] dev throw %.1f m ahead at %.2f %.2f %.2f -> smoke %p host %llu us\n", ahead, p[0], p[1], p[2], r, (unsigned long long)net::HostNowUs());
    return r ? 0 : -5;
}
#endif

}  // namespace v2::smoke

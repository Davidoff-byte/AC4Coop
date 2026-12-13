// sync/darts (darts.h).
#include "darts.h"
#include "kinds.h"
#include "owned.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/darts.h"
#include "../engine/world.h"
#include "../net/net.h"

namespace v2::darts {
namespace {

constexpr uint32_t kLineCap = 400;
constexpr uint64_t kStatsUs = 10000000;
uint32_t s_lines = 0, s_berserk = 0, s_sleep = 0, s_ours = 0, s_tx = 0, s_rx = 0, s_rxBody = 0, s_rxOwned = 0;
uint64_t g_lastStatsUs = 0;

const char* KindName(uint8_t k) { return k == engine::darts::kBerserk ? "berserk" : k == engine::darts::kSleep ? "sleep" : "?"; }

void OnHit(const net::InEvent& in) {
    net::Reader rd(in.ev.data, in.ev.len);
    const uint8_t kind = rd.U8();
    if (!rd.ok()) return;
    ++s_rx;
    void* body = owned::BodyOf(in.ev.netId);
    bool own = false;
    if (body) { ++s_rxBody; (void)owned::NetIdOf(body, &own); if (own) ++s_rxOwned; }
    if (s_lines < kLineCap) {
        ++s_lines;
        LOGI("[Dart] peer %u: %s on guard %08X -> body here %p (%s) host %llu us\n", in.peer, KindName(kind), in.ev.netId, body,
             !body ? "none" : own ? "we own it: the apply would run here" : "replica", (unsigned long long)net::HostNowUs());
    }
}

void Tick(void*, uint64_t nowUs) {
    engine::darts::Hit h[16];
    const int n = engine::darts::Drain(h, 16);
    void* me = engine::LocalPlayerEntity();
    for (int i = 0; i < n; ++i) {
        if (h[i].kind == engine::darts::kBerserk) ++s_berserk; else ++s_sleep;
        bool own = false;
        const uint32_t id = h[i].body ? owned::NetIdOf(h[i].body, &own) : 0;
        const bool fromUs = me && h[i].source == me;
        bool sent = false;
        if (fromUs) {
            ++s_ours;
            if (id) {
                net::Event ev; ev.type = wire::kDartHit; ev.netId = id;
                net::Writer w(ev.data, sizeof(ev.data));
                w.U8(h[i].kind);
                ev.len = (uint8_t)w.size();
                sent = net::PostEvent(net::kAllPeers, ev);
                if (sent) ++s_tx;
            }
        }
        if (s_lines < kLineCap) {
            ++s_lines;
            LOGI("[Dart] %s applied %u on body %p netId %08X (%s) source %p%s params %p sent %d host %llu us\n", KindName(h[i].kind), h[i].applied,
                 h[i].body, id, !id ? "unsynced" : own ? "ours" : "replica", h[i].source, fromUs ? " (our player)" : "", h[i].params, sent ? 1 : 0,
                 (unsigned long long)net::HostNowUs());
        }
    }
    if (nowUs - g_lastStatsUs >= kStatsUs && (s_berserk || s_sleep || s_rx)) {
        g_lastStatsUs = nowUs;
        LOGI("[Stats] darts berserk=%u sleep=%u ours=%u tx=%u rx=%u rxBody=%u rxOwned=%u\n", s_berserk, s_sleep, s_ours, s_tx, s_rx, s_rxBody,
             s_rxOwned);
    }
}

}  // namespace

void Init() {
    if (!Cfg().dartObserve) return;
    if (!engine::darts::InstallWatch()) { LOGE("[Dart] both reaction hooks refused (0x01986CC0 / 0x01763900 differ): DartObserve off\n"); return; }
    net::OnEventType(wire::kDartHit, &OnHit);
    tick::Register("darts", 266, &Tick);
    LOGI("[Dart] observe on: berserk / sleep reactions are logged; ours on a synced guard go to every peer (nothing is applied)\n");
}

}  // namespace v2::darts

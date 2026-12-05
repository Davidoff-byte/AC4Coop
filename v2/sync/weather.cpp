// sync/weather (weather.h).
#include "weather.h"
#include "kinds.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/ship.h"
#include "../engine/weather.h"
#include "../net/net.h"

namespace v2::weather {
namespace {

constexpr uint64_t kSendUs = 1000000, kStatsUs = 5000000, kRequestGapUs = 2000000, kHostStaleUs = 5000000;
constexpr uint8_t  kRecLen = 2 + 1 + 1 + 4;

struct Host { bool have = false; uint16_t presets = 0; int8_t cur = -1, goal = -1; float beaufort = -1.0f; uint64_t rxUs = 0; };
Host     g_host;
uint64_t g_lastSendUs = 0, g_lastStatsUs = 0, g_lastReqUs = 0, g_cycleUs = 0;
bool     g_jumped = false;
uint32_t s_tx = 0, s_rx = 0, s_requests = 0, s_refused = 0, s_lines = 0, s_match = 0;

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kWeather || r.rec.len != kRecLen || net::IsHost() || r.peer != 0) return; // review 2026-12-05 (F1): host authority; a relayed record carries its origin guest, never 0
    net::Reader rd(r.rec.data, r.rec.len);
    Host h;
    h.presets = rd.U16(); h.cur = (int8_t)rd.U8(); h.goal = (int8_t)rd.U8(); h.beaufort = rd.F32();
    if (!rd.ok()) return;
    h.have = true; h.rxUs = net::HostNowUs();
    g_host = h; ++s_rx;
}

void Tick(void*, uint64_t nowUs) {
    engine::weather::State me{};
    const bool haveMe = engine::weather::Read(&me);
    void* ship = engine::ship::PlayerShip();
    const float bMe = ship ? engine::weather::Beaufort(ship) : -1.0f;
    if (net::IsHost()) {
#ifdef AC4COOP_DEVTOOLS
        // [Dev] WeatherCycleSec: the host moves to its next preset every N s (the guest must follow: S-sea-soak W)
        if (const int sec = Cfg().devWeatherCycleSec; sec > 0 && haveMe && !me.busy && net::LivePeers() > 0) {
            if (!g_cycleUs) g_cycleUs = nowUs;
            if (nowUs - g_cycleUs >= (uint64_t)sec * 1000000) {
                g_cycleUs = nowUs;
                const int next = (me.goal + 1) % me.presets;
                const bool ok = engine::weather::Request(next, true);
                LOGI("[Weather] dev cycle: host requests preset %d (cur %d goal %d) ok %d host %llu us\n", next, me.cur, me.goal, ok ? 1 : 0,
                     (unsigned long long)net::HostNowUs());
            }
        }
#endif
        if (haveMe && net::LivePeers() > 0 && nowUs - g_lastSendUs >= kSendUs) {
            g_lastSendUs = nowUs;
            uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
            net::Writer w(body, sizeof(body));
            const size_t off = net::BeginState(w, net::HostNowUs());
            net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x700002u);
            net::Writer rw(r.data, sizeof(r.data));
            rw.U16(me.presets); rw.U8((uint8_t)me.cur); rw.U8((uint8_t)me.goal); rw.F32(bMe);
            r.kind = wire::kWeather; r.mask = 0; r.len = (uint8_t)rw.size();
            net::AddRecord(w, r);
            net::EndCount(w, off, 1);
            if (net::SendState(body, w.size())) ++s_tx;
        }
    } else if (haveMe) {
        engine::weather::StopRandom(true);   // every tick: a mission or a reload may clear it
        const bool fresh = g_host.have && net::HostNowUs() - g_host.rxUs < kHostStaleUs;
        if (fresh && g_host.presets == me.presets && g_host.goal >= 0 && me.goal != g_host.goal && !me.busy &&
            nowUs - g_lastReqUs >= kRequestGapUs) {
            g_lastReqUs = nowUs;
            const bool smooth = g_jumped;   // the first one jumps: no 60 s blend from a storm to a clear sky
            if (engine::weather::Request(g_host.goal, smooth)) {
                ++s_requests; g_jumped = true;
                LOGI("[Weather] request preset %d (%s; mine cur %d goal %d, host cur %d goal %d, %u presets) host %llu us\n", g_host.goal,
                     smooth ? "blend" : "jump", me.cur, me.goal, g_host.cur, g_host.goal, me.presets, (unsigned long long)net::HostNowUs());
            } else {
                ++s_refused;
            }
        }
    }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        if (!net::IsHost() && haveMe && g_host.have) { ++s_lines; if (me.cur == g_host.cur) ++s_match; }
        LOGI("[Stats] weather host=%d tx=%u rx=%u | self cur=%d goal=%d n=%u busy=%d stop=%d beaufort=%.2f | host cur=%d goal=%d n=%u "
             "beaufort=%.2f | requests=%u refused=%u match=%u of %u host %llu us\n", net::IsHost() ? 1 : 0, s_tx, s_rx, haveMe ? me.cur : -1,
             haveMe ? me.goal : -1, haveMe ? me.presets : 0, haveMe ? me.busy : 0, haveMe ? me.stopRandom : 0, bMe, g_host.cur,
             g_host.goal, g_host.presets, g_host.beaufort, s_requests, s_refused, s_match, s_lines, (unsigned long long)net::HostNowUs());
    }
}

}  // namespace

void Init() {
    if (!Cfg().worldWeather) return;
    net::OnRecordKind(wire::kWeather, &OnRec);
    tick::Register("weather", 260, &Tick);
    LOGI("[Weather] on (host leads; the guest's random weather stays off)\n");
}

}  // namespace v2::weather

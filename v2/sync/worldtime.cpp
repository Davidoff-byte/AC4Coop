// sync/worldtime (worldtime.h).
#include "worldtime.h"
#include "kinds.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../sdk/env.h"
#include "../net/net.h"

#include <cmath>

namespace v2::worldtime {
namespace {

constexpr uint64_t kSendUs = 1000000, kStatsUs = 5000000;
constexpr uint8_t  kRecLen = 4;
constexpr float    kEps = 0.02f;   // hours (S-sea-defaults run 2: at 0.05, the S-world bar itself, drift between corrections read 0.052-0.07 at the 5 s samples)

float Diff(float a, float b) { return fmodf(a - b + 36.0f, 24.0f) - 12.0f; }   // a - b on the 24 h circle, in [-12, 12)

float    g_host = -1.0f;
uint64_t g_hostUs = 0, g_lastSendUs = 0, g_lastStatsUs = 0, g_jumpUs = 0;
bool     g_pending = false;
uint32_t s_tx = 0, s_rx = 0, s_applied = 0, s_refused = 0, s_lines = 0;

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kWorldTime || r.rec.len != kRecLen || net::IsHost() || r.peer != 0) return; // review 2026-12-05 (F1): host authority; a relayed record carries its origin guest, never 0
    net::Reader rd(r.rec.data, r.rec.len);
    const float h = rd.F32();
    if (!rd.ok() || !(h >= 0.0f && h < 24.0f)) return;
    g_host = h; g_hostUs = net::HostNowUs(); g_pending = true; ++s_rx;
}

void Tick(void*, uint64_t nowUs) {
    float me = -1.0f;
    const bool haveMe = sdk::env::weather::TimeOfDay(&me);
    if (net::IsHost()) {
#ifdef AC4COOP_DEVTOOLS
        // [Dev] WorldTimeJumpSec: the host's clock jumps 3 h every N s (the guest must follow: S-world)
        if (const int sec = Cfg().devWorldTimeJumpSec; sec > 0 && haveMe && net::LivePeers() > 0) {
            if (!g_jumpUs) g_jumpUs = nowUs;
            if (nowUs - g_jumpUs >= (uint64_t)sec * 1000000) {
                g_jumpUs = nowUs;
                const float to = fmodf(me + 3.0f, 24.0f);
                const bool ok = sdk::env::weather::SetTimeOfDay(to);
                float after = -1.0f; sdk::env::weather::TimeOfDay(&after);
                LOGI("[ToD] dev jump host %.3f -> %.3f (read %.3f) ok %d host %llu us\n", me, to, after, ok ? 1 : 0, (unsigned long long)net::HostNowUs());
                if (ok) { me = after; g_lastSendUs = 0; }   // send the new value now
            }
        }
#endif
        if (haveMe && net::LivePeers() > 0 && (!g_lastSendUs || nowUs - g_lastSendUs >= kSendUs)) {
            g_lastSendUs = nowUs;
            uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
            net::Writer w(body, sizeof(body));
            const size_t off = net::BeginState(w, net::HostNowUs());
            net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x700003u);
            net::Writer rw(r.data, sizeof(r.data));
            rw.F32(me);
            r.kind = wire::kWorldTime; r.mask = 0; r.len = (uint8_t)rw.size();
            net::AddRecord(w, r);
            net::EndCount(w, off, 1);
            if (net::SendState(body, w.size())) ++s_tx;
        }
    } else if (haveMe && g_pending) {
        g_pending = false;
        if (fabsf(Diff(g_host, me)) > kEps) {
            const bool ok = sdk::env::weather::SetTimeOfDay(g_host);
            if (ok) ++s_applied; else ++s_refused;
            float after = -1.0f; sdk::env::weather::TimeOfDay(&after);
            static uint32_t s_al = 0;
            if (s_al++ < 2000)
                LOGI("[ToD] apply host %.3f before %.3f after %.3f ok %d age %llu ms host %llu us\n", g_host, me, after, ok ? 1 : 0,
                     (unsigned long long)((net::HostNowUs() - g_hostUs) / 1000), (unsigned long long)net::HostNowUs());
        }
    }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        const float d = haveMe && g_host >= 0.0f ? Diff(g_host, me) : 0.0f;
        LOGI("[Stats] worldtime host=%d self=%.3f hostValue=%.3f d=%.3f tx=%u rx=%u applied=%u refused=%u host %llu us\n", net::IsHost() ? 1 : 0,
             haveMe ? me : -1.0f, g_host, d, s_tx, s_rx, s_applied, s_refused, (unsigned long long)net::HostNowUs());
        ++s_lines;
    }
}

}  // namespace

void Init() {
    if (!Cfg().worldTime) return;
    net::OnRecordKind(wire::kWorldTime, &OnRec);
    tick::Register("worldtime", 262, &Tick);
    LOGI("[ToD] on (host leads; the guest takes the host's time when it differs by more than %.2f h)\n", kEps);
}

}  // namespace v2::worldtime

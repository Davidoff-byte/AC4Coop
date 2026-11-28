// sync/presence: the smallest end-to-end use of net v2, and the S-link oracle (docs/v2/ARCHITECTURE.md s9).
//  - every 50 ms a STATE record (kind kPresence): this copy's tick count and the host time it was sent at;
//  - every 1 s a reliable event (type kBeat) with a counter.
// The receiver counts records, their age (host now - stamp: one-way delay plus the clock error) and checks the beats are
// contiguous per peer. No engine calls: it runs in the game tick only so the tick -> net -> tick path is the one the
// sync modules will use.
#include "presence.h"
#include "kinds.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../net/net.h"

#include <cstring>

namespace v2::presence {
namespace {

uint64_t g_lastSendUs = 0, g_lastBeatUs = 0, g_lastStatsUs = 0;
uint32_t g_beatOut = 0;
uint32_t g_beatIn[net::kMaxPeers] = {}, g_beatGaps = 0, g_beatsRx = 0;
uint32_t g_recs = 0;
int64_t  g_ageMin = INT64_MAX, g_ageMax = INT64_MIN, g_ageSum = 0;

void OnPresence(const net::InRecord& r) {
    ++g_recs;
    const int64_t age = (int64_t)(net::HostNowUs() - r.stampUs);
    if (age < g_ageMin) g_ageMin = age;
    if (age > g_ageMax) g_ageMax = age;
    g_ageSum += age;
}

void OnBeat(const net::InEvent& e) {
    uint32_t n = 0;
    if (e.ev.len >= 4) memcpy(&n, e.ev.data, 4);
    if (e.peer < net::kMaxPeers) {
        // A beat counter restarts at 1 with a new session of that peer.
        if (n != g_beatIn[e.peer] + 1 && n != 1) ++g_beatGaps;
        g_beatIn[e.peer] = n;
    }
    ++g_beatsRx;
}

void Tick(void*, uint64_t nowUs) {
    net::TickDrain();
    if (nowUs - g_lastSendUs >= 50000 && net::LivePeers() > 0) {
        g_lastSendUs = nowUs;
        uint8_t body[64];
        net::Writer w(body, sizeof(body));
        const uint64_t hostNow = net::HostNowUs();
        const size_t off = net::BeginState(w, hostNow);
        net::Record rec; rec.netId = 0; rec.kind = wire::kPresence; rec.len = 8;
        const uint64_t ticks = tick::TickCount();
        memcpy(rec.data, &ticks, 8);
        net::AddRecord(w, rec);
        net::EndCount(w, off, 1);
        net::SendState(body, w.size());
    }
    if (nowUs - g_lastBeatUs >= 1000000 && net::LivePeers() > 0) {
        g_lastBeatUs = nowUs;
        net::Event e; e.type = wire::kBeat; e.len = 4;
        ++g_beatOut; memcpy(e.data, &g_beatOut, 4);
        net::PostEvent(net::kAllPeers, e);
    }
    if (nowUs - g_lastStatsUs >= 5000000) {
        g_lastStatsUs = nowUs;
        LOGI("[Stats] presence recs=%u ageUs min=%lld avg=%lld max=%lld beatsOut=%u beatsIn=%u beatGaps=%u self=%u host=%d "
             "live=%d sync=%d\n", g_recs, g_recs ? (long long)g_ageMin : 0, g_recs ? (long long)(g_ageSum / g_recs) : 0,
             g_recs ? (long long)g_ageMax : 0, g_beatOut, g_beatsRx, g_beatGaps, net::SelfId(), net::IsHost() ? 1 : 0,
             net::LivePeers(), net::HostClockSynced() ? 1 : 0);
        g_recs = 0; g_ageMin = INT64_MAX; g_ageMax = INT64_MIN; g_ageSum = 0;
    }
}

}  // namespace

void Init() {
    net::OnRecordKind(wire::kPresence, &OnPresence);
    net::OnEventType(wire::kBeat, &OnBeat);
    tick::Register("presence", 100, &Tick);
}

}  // namespace v2::presence

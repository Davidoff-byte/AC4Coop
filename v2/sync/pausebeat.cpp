// sync/pausebeat (pausebeat.h). Sender: the net thread hook (pure reads + net::SendState, which is multi-producer safe).
// Receiver: the game tick (record handler + a timeout), logs only.
#include "pausebeat.h"
#include "kinds.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../sdk/world.h"
#include "../net/codec.h"
#include "../net/net.h"
#include "../net/registry.h"
#include <atomic>

namespace v2::pausebeat {
namespace {

constexpr uint8_t  kFormat = 1;
constexpr uint8_t  kRecLen = 1 + 1 + 2 + 4;      // format u8 | paused u8 | engine frames in the last 100 ms u16 | tick age ms u32
constexpr uint64_t kSampleUs = 100000;           // the counter is read every 100 ms
constexpr uint64_t kStaleUs = 300000;            // paused = the counter > 0 and no tick for 300 ms
constexpr uint64_t kBeatUs = 500000;             // a beat every 500 ms while paused
constexpr uint64_t kLostUs = 1500000;            // the receiver ends a pause after 1.5 s without a beat

// net thread only
uint64_t g_nextSampleUs = 0, g_nextBeatUs = 0, g_tickSeenUs = 0, g_ticks = 0;
uint32_t g_frames = 0;
bool     g_paused = false;
int      g_endBeats = 0;
std::atomic<uint32_t> s_tx{0}, s_pauses{0};

// game tick only
struct Peer { bool paused = false; uint64_t lastRxUs = 0, sinceUs = 0; int count = 0; uint32_t beats = 0; };
Peer     g_peer[net::kMaxPeers];
uint32_t s_rx = 0, s_bad = 0, s_lines = 0;
uint64_t g_lastStatsUs = 0;

void SendBeat(bool paused, int count, uint32_t ageMs) {
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const size_t off = net::BeginState(w, net::HostNowUs());
    net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x70001Cu);
    net::Writer rw(r.data, sizeof(r.data));
    rw.U8(kFormat); rw.U8(paused ? 1 : 0); rw.U16((uint16_t)(int16_t)count); rw.U32(ageMs);
    r.kind = wire::kPeerPaused; r.mask = 0; r.len = (uint8_t)rw.size();
    net::AddRecord(w, r);
    net::EndCount(w, off, 1);
    if (net::SendState(body, w.size())) s_tx.fetch_add(1, std::memory_order_relaxed);
}

void Beat(uint64_t now) {   // net thread
    if (now < g_nextSampleUs) return;
    g_nextSampleUs = now + kSampleUs;
    const uint64_t t = tick::TickCount();
    if (t != g_ticks) { g_ticks = t; g_tickSeenUs = now; }
    if (!g_tickSeenUs || net::LivePeers() == 0) return;   // never ticked yet (loading) or alone: nothing to tell
    const uint64_t age = now - g_tickSeenUs;
    // probe run 1 (pause-2026-12-08.md): World +0x8BC is only a 0.2 s transient at the map's opening, not the pause. The
    // signal is the engine loop still running (its pass counter moved in the last 100 ms) while our tick has stopped.
    const uint32_t f = sdk::world::EngineFrames();
    const int c = (int)(f - g_frames);
    g_frames = f;
    const bool paused = c > 0 && age >= kStaleUs;
    if (paused && !g_paused) { g_nextBeatUs = 0; s_pauses.fetch_add(1, std::memory_order_relaxed); }
    if (!paused && g_paused) g_endBeats = 3;              // the end, three times (state records are unreliable)
    g_paused = paused;
    if (paused && now >= g_nextBeatUs) { g_nextBeatUs = now + kBeatUs; SendBeat(true, c, (uint32_t)(age / 1000)); }
    else if (!paused && g_endBeats > 0) { --g_endBeats; SendBeat(false, c, (uint32_t)(age / 1000)); }
}

void Show(uint8_t peer, Peer& p, bool paused, const char* why) {
    if (s_lines >= 2000) return;
    ++s_lines;
    LOGI("[Status] peer %u paused %d (%s; engine frames %d per 100 ms, %u beats, %llu ms) host %llu us\n", peer, paused ? 1 : 0, why, p.count, p.beats,
         (unsigned long long)(paused ? 0 : (net::HostNowUs() - p.sinceUs) / 1000), (unsigned long long)net::HostNowUs());
}

void OnRec(const net::InRecord& r) {   // game tick (net drain)
    if (r.rec.kind != wire::kPeerPaused) return;
    if (r.rec.len != kRecLen || r.peer >= net::kMaxPeers || r.peer == net::SelfId()) { ++s_bad; return; }
    net::Reader rd(r.rec.data, r.rec.len);
    if (rd.U8() != kFormat) { ++s_bad; return; }
    const bool paused = rd.U8() != 0; const int count = (int16_t)rd.U16(); (void)rd.U32();
    if (!rd.ok()) { ++s_bad; return; }
    ++s_rx;
    Peer& p = g_peer[r.peer];
    p.lastRxUs = net::HostNowUs(); p.count = count;
    if (paused) ++p.beats;
    if (paused && !p.paused) { p.paused = true; p.sinceUs = p.lastRxUs; p.beats = 1; Show(r.peer, p, true, "its engine runs, its tick stopped"); }
    else if (!paused && p.paused) { p.paused = false; Show(r.peer, p, false, "resumed"); }
}

void Tick(void*, uint64_t nowUs) {
    const uint64_t h = net::HostNowUs();
    for (uint8_t i = 0; i < net::kMaxPeers; ++i) {
        Peer& p = g_peer[i];
        if (p.paused && h - p.lastRxUs > kLostUs) { p.paused = false; Show(i, p, false, "no beat for 1.5 s"); }
    }
    if (nowUs - g_lastStatsUs >= 5000000) {
        g_lastStatsUs = nowUs;
        LOGI("[Stats] pausebeat tx=%u pauses=%u rx=%u bad=%u host %llu us\n", s_tx.load(), s_pauses.load(), s_rx, s_bad,
             (unsigned long long)h);
    }
}

}  // namespace

void Init() {
    if (!Cfg().pauseBeat) return;
    net::OnRecordKind(wire::kPeerPaused, &OnRec);
    tick::Register("pausebeat", 267, &Tick);
    net::SetNetThreadHook(&Beat);
    LOGI("[Status] pause beat on (the net thread sends 'paused' every 500 ms while the engine loop runs and our tick has stopped for 300 ms)\n");
}

}  // namespace v2::pausebeat

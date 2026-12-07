// sync/status (status.h). Pure reads of our own player (engine/npc PlayerHealthService, world LocalPlayerEntity), no engine
// calls; the game tick sends, the net drain stores.
#include "status.h"
#include "kinds.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/npc.h"
#include "../engine/world.h"
#include "../net/net.h"

namespace v2::status {
namespace {

constexpr uint64_t kSendUs = 500000, kStatsUs = 5000000;
constexpr uint8_t  kFormat = 1;
constexpr uint8_t  kRecLen = 1 + 2 + 2 + 1 + 2;   // format u8 | life i16 | maxLife i16 | flags u8 | reloads u16

Status   g_peer[net::kMaxPeers];
Status   g_self;
void*    g_lastEnt = nullptr;
uint64_t g_lastSendUs = 0, g_lastStatsUs = 0;
uint32_t s_tx = 0, s_rx = 0, s_bad = 0, s_changes = 0, s_lines = 0;

unsigned long long HostUs() { return (unsigned long long)net::HostNowUs(); }

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kPlayerStatus) return;
    if (r.rec.len != kRecLen || r.peer >= net::kMaxPeers || r.peer == net::SelfId()) { ++s_bad; return; }
    net::Reader rd(r.rec.data, r.rec.len);
    if (rd.U8() != kFormat) { ++s_bad; return; }
    Status s;
    s.life = (int16_t)rd.U16(); s.maxLife = (int16_t)rd.U16(); s.flags = rd.U8(); s.reloads = rd.U16();
    if (!rd.ok()) { ++s_bad; return; }
    s.have = true; s.rxUs = net::HostNowUs();
    Status& o = g_peer[r.peer];
    const bool changed = !o.have || o.flags != s.flags || o.reloads != s.reloads || o.maxLife != s.maxLife ||
                         (o.life != s.life);
    if (changed && s_lines < 2000) {
        ++s_lines; ++s_changes;
        LOGI("[Status] peer %u life %d/%d dead %u noPlayer %u reloads %u host %llu us\n", r.peer, s.life, s.maxLife,
             (s.flags & kDead) ? 1u : 0u, (s.flags & kNoPlayer) ? 1u : 0u, s.reloads, HostUs());
    }
    o = s; ++s_rx;
}

void Send() {
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const size_t off = net::BeginState(w, net::HostNowUs());
    net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x700026u);
    net::Writer rw(r.data, sizeof(r.data));
    rw.U8(kFormat); rw.U16((uint16_t)g_self.life); rw.U16((uint16_t)g_self.maxLife); rw.U8(g_self.flags); rw.U16(g_self.reloads);
    r.kind = wire::kPlayerStatus; r.mask = 0; r.len = (uint8_t)rw.size();
    net::AddRecord(w, r);
    net::EndCount(w, off, 1);
    if (net::SendState(body, w.size())) ++s_tx;
}

void Tick(void*, uint64_t nowUs) {
    void* ent = engine::LocalPlayerEntity();
    Status now = g_self;
    if (ent != g_lastEnt) { if (ent && g_lastEnt) ++now.reloads; g_lastEnt = ent; }
    const uint32_t svc = ent ? engine::npc::PlayerHealthService(ent) : 0;
    now.life = (int16_t)(svc ? engine::npc::Life(svc) : -1);
    now.maxLife = (int16_t)(svc ? engine::npc::MaxLife(svc) : 0);
    now.flags = (uint8_t)((!ent || !svc ? kNoPlayer : 0) | (svc && now.life <= 0 ? kDead : 0));
    const bool dirty = now.life != g_self.life || now.maxLife != g_self.maxLife || now.flags != g_self.flags || now.reloads != g_self.reloads;
    now.have = true;
    g_self = now;
    static uint32_t s_selfLines = 0;
    if (dirty && s_selfLines < 2000) {   // the S-status oracle pairs each peer line with this one
        ++s_selfLines;
        LOGI("[Status] self life %d/%d dead %u noPlayer %u reloads %u host %llu us\n", now.life, now.maxLife,
             (now.flags & kDead) ? 1u : 0u, (now.flags & kNoPlayer) ? 1u : 0u, now.reloads, HostUs());
    }
    if (net::LivePeers() > 0 && (dirty || nowUs - g_lastSendUs >= kSendUs)) { g_lastSendUs = nowUs; Send(); }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        LOGI("[Stats] status self life=%d/%d flags=%u reloads=%u tx=%u rx=%u bad=%u changes=%u host %llu us\n", g_self.life,
             g_self.maxLife, g_self.flags, g_self.reloads, s_tx, s_rx, s_bad, s_changes, HostUs());
    }
}

}  // namespace

bool Partner(uint8_t peer, Status& out) {
    if (peer >= net::kMaxPeers || !g_peer[peer].have) return false;
    out = g_peer[peer];
    return true;
}

void Init() {
    if (!Cfg().playerStatus) return;
    net::OnRecordKind(wire::kPlayerStatus, &OnRec);
    tick::Register("status", 266, &Tick);
    LOGI("[Status] on (our player's life, max, dead, no player, reloads to every peer: 2 Hz + on change)\n");
}

}  // namespace v2::status

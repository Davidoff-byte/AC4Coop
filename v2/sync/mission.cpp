// sync/mission (mission.h): [Coop] MissionObserve, the quest-sync measurement. Every copy reads its own story mission
// (engine/mission, pure reads) and sends it to every peer, 1 Hz + on change; each side logs its own changes and the peer's,
// and counts the 5 s windows in which the pair is in the same mission / on the same objective. Nothing is applied: it
// answers whether the two copies' mission ids and objective indices are comparable before any follow is built.
#include "mission.h"
#include "kinds.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../sdk/player.h"
#include "../net/net.h"

namespace v2::mission {
namespace {

namespace em = sdk::player::mission;

constexpr uint64_t kSendUs = 1000000, kStatsUs = 5000000;
constexpr uint8_t  kFormat = 1;
constexpr uint8_t  kRecLen = 1 + 1 + 8 + 1 + 2 + 4 + 1;   // format | flags | missionId u64 | objCount u8 | objIndex i16 | objVt u32 | objState u8
constexpr uint8_t  kFManager = 1, kFBound = 2, kFRebuild = 4;

struct Rec { bool have = false; uint8_t flags = 0; uint64_t id = 0; uint8_t count = 0; int16_t index = -1; uint32_t vt = 0; uint8_t st = 0xFF; };

Rec      g_self, g_peer[net::kMaxPeers];
uint64_t g_lastSendUs = 0, g_lastStatsUs = 0;
uint32_t s_tx = 0, s_rx = 0, s_bad = 0, s_selfChanges = 0, s_peerChanges = 0;
uint32_t s_sameMission = 0, s_diffMission = 0, s_sameObj = 0, s_diffObj = 0;   // per stats window with both bound
// objective state changes (the 0x0072F370 watch): ours by object id, so a peer's change reads as known here or not
struct Known { uint64_t id; uint8_t state; };
constexpr int kKnown = 256;
Known    g_known[kKnown]; int g_nKnown = 0;
bool     g_watch = false;
uint32_t s_chSelf = 0, s_chNoId = 0, s_chTx = 0, s_chRx = 0, s_chRxKnown = 0, s_chRxSame = 0, s_chLines = 0;
Known* Find(uint64_t id) { for (int i = 0; i < g_nKnown; ++i) if (g_known[i].id == id) return &g_known[i]; return nullptr; }
void Remember(uint64_t id, uint8_t st) {
    if (Known* k = Find(id)) { k->state = st; return; }
    if (g_nKnown < kKnown) g_known[g_nKnown++] = Known{ id, st };
}

unsigned long long HostUs() { return (unsigned long long)net::HostNowUs(); }
bool Differs(const Rec& a, const Rec& b) {
    return a.have != b.have || a.flags != b.flags || a.id != b.id || a.count != b.count || a.index != b.index || a.vt != b.vt || a.st != b.st;
}
void Line(const char* who, unsigned peer, const Rec& r) {
    LOGI("[Mission] %s %u: manager %u bound %u rebuilding %u mission %016llX objective %d of %u vt %08X state %u host %llu us\n", who, peer,
         (r.flags & kFManager) ? 1u : 0u, (r.flags & kFBound) ? 1u : 0u, (r.flags & kFRebuild) ? 1u : 0u, (unsigned long long)r.id,
         r.index, r.count, r.vt, r.st, HostUs());
}

void OnRec(const net::InRecord& r) {
    if (r.rec.kind != wire::kMission) return;
    if (r.rec.len != kRecLen || r.peer >= net::kMaxPeers || r.peer == net::SelfId()) { ++s_bad; return; }
    net::Reader rd(r.rec.data, r.rec.len);
    if (rd.U8() != kFormat) { ++s_bad; return; }
    Rec x; x.have = true;
    x.flags = rd.U8(); x.id = rd.U64(); x.count = rd.U8(); x.index = (int16_t)rd.U16(); x.vt = rd.U32(); x.st = rd.U8();
    if (!rd.ok()) { ++s_bad; return; }
    if (Differs(x, g_peer[r.peer]) && s_peerChanges < 2000) { ++s_peerChanges; Line("peer", r.peer, x); }
    g_peer[r.peer] = x; ++s_rx;
}

void OnChange(const net::InEvent& in) {
    net::Reader rd(in.ev.data, in.ev.len);
    const uint64_t id = rd.U64(); const uint32_t vt = rd.U32(); const uint8_t from = rd.U8(), to = rd.U8(); const uint64_t mid = rd.U64();
    if (!rd.ok()) { ++s_bad; return; }
    ++s_chRx;
    const Known* k = Find(id);
    if (k) { ++s_chRxKnown; if (k->state == to) ++s_chRxSame; }
    if (s_chLines < 2000) {
        ++s_chLines;
        LOGI("[Mission] peer %u change objective %016llX vt %08X state %u -> %u in mission %016llX | here: %s %d host %llu us\n", in.peer,
             (unsigned long long)id, vt, from, to, (unsigned long long)mid, k ? "known, state" : "unknown", k ? (int)k->state : -1, HostUs());
    }
}

void Changes() {
    em::Change c[32];
    const int nc = em::Drain(c, 32);
    for (int i = 0; i < nc; ++i) {
        ++s_chSelf;
        const uint64_t id = em::ObjectIdOf(c[i].obj, c[i].vt);
        if (!id) ++s_chNoId; else Remember(id, c[i].to);
        bool sent = false;
        if (id && net::LivePeers() > 0) {
            net::Event ev; ev.type = wire::kMissionState; ev.netId = 0;
            net::Writer w(ev.data, sizeof(ev.data));
            w.U64(id); w.U32(c[i].vt); w.U8(c[i].from); w.U8(c[i].to); w.U64(g_self.id);
            ev.len = (uint8_t)w.size();
            sent = net::PostEvent(net::kAllPeers, ev);
            if (sent) ++s_chTx;
        }
        if (s_chLines < 2000) {
            ++s_chLines;
            LOGI("[Mission] self change objective %016llX (%p) vt %08X state %u -> %u in mission %016llX sent %d host %llu us\n",
                 (unsigned long long)id, c[i].obj, c[i].vt, c[i].from, c[i].to, (unsigned long long)g_self.id, sent ? 1 : 0, HostUs());
        }
    }
}

void Send() {
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer w(body, sizeof(body));
    const size_t off = net::BeginState(w, net::HostNowUs());
    net::Record r; r.netId = net::MakeNetId(net::SelfId(), 0x700027u);
    net::Writer rw(r.data, sizeof(r.data));
    rw.U8(kFormat); rw.U8(g_self.flags); rw.U64(g_self.id); rw.U8(g_self.count); rw.U16((uint16_t)g_self.index); rw.U32(g_self.vt); rw.U8(g_self.st);
    r.kind = wire::kMission; r.mask = 0; r.len = (uint8_t)rw.size();
    net::AddRecord(w, r);
    net::EndCount(w, off, 1);
    if (net::SendState(body, w.size())) ++s_tx;
}

void Tick(void*, uint64_t nowUs) {
    if (g_watch) Changes();
    em::Now n;
    Rec x; x.have = true;
    if (em::Read(n)) {
        x.flags = (uint8_t)(kFManager | (n.bound ? kFBound : 0) | (n.rebuilding ? kFRebuild : 0));
        if (n.rebuilding) x = Rec{ true, (uint8_t)(g_self.flags | kFRebuild), g_self.id, g_self.count, g_self.index, g_self.vt, g_self.st };   // hold the last values
        else { x.id = n.missionId; x.count = n.objCount; x.index = n.objIndex; x.vt = n.objVt; x.st = n.objState; }
    }
    const bool dirty = Differs(x, g_self);
    if (dirty && s_selfChanges < 2000) { ++s_selfChanges; Line("self", net::SelfId(), x); }
    g_self = x;
    if (net::LivePeers() > 0 && (dirty || nowUs - g_lastSendUs >= kSendUs)) { g_lastSendUs = nowUs; Send(); }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        for (int p = 0; p < net::kMaxPeers; ++p) {
            const Rec& o = g_peer[p];
            if (!o.have || p == net::SelfId() || !(o.flags & kFBound) || !(g_self.flags & kFBound)) continue;
            if (o.id == g_self.id) { ++s_sameMission; if (o.index == g_self.index && o.vt == g_self.vt) ++s_sameObj; else ++s_diffObj; }
            else ++s_diffMission;
        }
        LOGI("[Stats] mission self=%016llX obj=%d/%u bound=%u tx=%u rx=%u bad=%u windows sameMission=%u diffMission=%u sameObj=%u diffObj=%u host %llu us\n",
             (unsigned long long)g_self.id, g_self.index, g_self.count, (g_self.flags & kFBound) ? 1u : 0u, s_tx, s_rx, s_bad,
             s_sameMission, s_diffMission, s_sameObj, s_diffObj, HostUs());
        LOGI("[Stats] missionchange watch=%u self=%u noId=%u tx=%u rx=%u rxKnown=%u rxSameState=%u known=%d\n", g_watch ? 1u : 0u,
             s_chSelf, s_chNoId, s_chTx, s_chRx, s_chRxKnown, s_chRxSame, g_nKnown);
    }
}

}  // namespace

void Init() {
    if (!Cfg().missionObserve) return;
    net::OnRecordKind(wire::kMission, &OnRec);
    net::OnEventType(wire::kMissionState, &OnChange);
    g_watch = em::InstallWatch();
    LOGI("[Mission] objective watch (0x0072F370) %s\n", g_watch ? "installed" : "NOT installed");
    tick::Register("mission", 267, &Tick);
    LOGI("[Mission] observe on (our story mission and objective to every peer, 1 Hz + on change; nothing applied)\n");
}

}  // namespace v2::mission

// sync/rewards (rewards.h).
#include "rewards.h"
#include "kinds.h"
#include "peership.h"
#include "ships.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../sdk/naval.h"
#include "../sdk/player.h"
#include "../net/net.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <windows.h>

namespace v2::rewards {
namespace {

namespace er = sdk::player::rewards;

constexpr int      kItemsPerEvent = 9;   // seq u32 | flags u8 | n u8 | n x (type u16 | count u32) <= kMaxEventPayload 64
constexpr uint64_t kStatsUs = 5000000;
std::atomic<uint32_t> g_windowMs{180000};

uint32_t s_gates = 0, s_swapped = 0, s_ghostNoHit = 0, s_local = 0, s_none = 0, s_other = 0, s_rolled = 0;
uint32_t s_plunders = 0, s_sent = 0, s_noShip = 0, s_rx = 0, s_granted = 0, s_dup = 0, s_notEligible = 0, s_grantFail = 0;

// The drop gate's policy (any thread): a partner's ghost counts as us when our own player hit the ship within the window.
bool Policy(void* gcl, void* ent, int, uint32_t* ageMs) {
    const uint32_t id = sdk::naval::pvp::NetIdOf(gcl, ent);
    *ageMs = id ? sdk::naval::pvp::LocalHitAgeMs(id) : 0xFFFFFFFFu;
    return id && *ageMs <= g_windowMs.load(std::memory_order_acquire);
}

const char* AttName(uint8_t a) { return a == er::kAttNone ? "none" : a == er::kAttLocal ? "ours" : a == er::kAttGhost ? "ghost" : "other"; }

void DrainGates() {
    er::GateRec r;
    while (er::TakeGate(&r)) {
        ++s_gates;
        if (r.swapped) ++s_swapped;
        if (r.rolled) ++s_rolled;
        if (r.att == er::kAttGhost && !r.swapped) ++s_ghostNoHit;
        if (r.att == er::kAttLocal) ++s_local; else if (r.att == er::kAttNone) ++s_none; else if (r.att == er::kAttOther) ++s_other;
        const uint32_t id = sdk::naval::pvp::NetIdOf(r.gcl, r.ent);
        char age[24]; if (r.ageMs == 0xFFFFFFFFu) strcpy_s(age, "none"); else sprintf_s(age, "%u ms ago", r.ageMs);
        LOGI("[Rewards] gate %s ship %08X att %s peer %d our hit %s swapped %u rolled %u roll %.4f p %.3f host %llu us\n",
             r.kind == er::kSupply ? "supply" : "survivors", id, AttName(r.att), (int)r.peer, age, (unsigned)r.swapped, (unsigned)r.rolled,
             r.roll, r.prob, (unsigned long long)net::HostNowUs());
    }
}

// ---- capture: the plunder relay ------------------------------------------------------------------------------------
// A granted item's count, read again until it lands (CheckLandings; game tick only).
constexpr uint64_t kLandUs = 3000000;
struct Landing { bool used; uint8_t peer; uint32_t seq, type, count, before; uint64_t startUs; };
Landing  g_land[16];
uint32_t s_landed = 0, s_landBad = 0, s_landLost = 0;
void Expect(uint8_t peer, uint32_t seq, uint32_t type, uint32_t count, uint32_t before) {
    for (Landing& l : g_land) if (!l.used) { l = Landing{ true, peer, seq, type, count, before, 0 }; return; }
    ++s_landLost;
}

uint32_t g_seq = 0;
struct Seen { uint8_t peer; uint32_t seq; };
Seen g_seen[64]; int g_seenN = 0, g_seenHead = 0;

bool SeenBefore(uint8_t peer, uint32_t seq) {
    for (int i = 0; i < g_seenN; ++i) if (g_seen[i].peer == peer && g_seen[i].seq == seq) return true;
    if (g_seenN < 64) g_seen[g_seenN++] = Seen{ peer, seq };
    else { g_seen[g_seenHead] = Seen{ peer, seq }; g_seenHead = (g_seenHead + 1) % 64; }
    return false;
}

// One event per kItemsPerEvent items; `copies` > 1 sends the same event again (DevTools: the dedup check).
void SendPlunder(uint32_t netId, const uint32_t* type, const uint32_t* count, int n, bool test, int copies, const char* what) {
    for (int base = 0; base < n || (base == 0 && n == 0); base += kItemsPerEvent) {
        const int m = n - base < kItemsPerEvent ? n - base : kItemsPerEvent;
        net::Event e; e.type = wire::kReward; e.netId = netId;
        net::Writer w(e.data, sizeof(e.data));
        // review 2026-12-05 (S6): a re-joined copy (same peer id, a new process) must not repeat the old one's numbers, which
    // the receiver still holds as seen: the first number is per process
    if (!g_seq) g_seq = ((GetTickCount() << 8) ^ (GetCurrentProcessId() << 20) ^ GetCurrentProcessId()) | 0x10000u;
    const uint32_t seq = ++g_seq;
        w.U32(seq); w.U8(test ? 1 : 0); w.U8((uint8_t)m);
        char items[160]; int o = 0; items[0] = 0;
        for (int i = 0; i < m; ++i) {
            w.U16((uint16_t)type[base + i]); w.U32(count[base + i]);
            if (o < (int)sizeof(items) - 24) o += sprintf_s(items + o, sizeof(items) - o, " %u:%u", type[base + i], count[base + i]);   // 9 x 22 > 160
        }
        e.len = (uint8_t)w.size();
        int ok = 0;
        for (int c = 0; c < copies; ++c) ok += net::PostEvent(net::kAllPeers, e) ? 1 : 0;
        s_sent += (uint32_t)ok;
        LOGI("[Rewards] plunder %s ship %08X seq %u test %d items%s sent %d of %d host %llu us\n", what, netId, seq, test ? 1 : 0, items, ok,
             copies, (unsigned long long)net::HostNowUs());
        if (n == 0) break;
    }
}

void DrainPlunders(uint64_t nowUs) {
    er::Plunder p;
    while (er::TakePlunder(&p)) {
        ++s_plunders;
        const uint32_t id = ships::LocalBoardingNetId(nowUs);
        if (!id) {
            ++s_noShip;
            LOGW("[Rewards] plunder on our copy (%u item(s), %u over the cap) for no boarded ship we sync ([Coop] Boarding off?): not shared\n",
                 (unsigned)p.n, p.dropped);
            continue;
        }
        SendPlunder(id, p.type, p.count, p.n, false, 1, "captured, sent");
    }
}

void OnReward(const net::InEvent& in) {
    if (in.ev.type != wire::kReward) return;
    net::Reader r(in.ev.data, in.ev.len);
    const uint32_t seq = r.U32(); const uint8_t flags = r.U8(); const uint8_t n = r.U8();
    uint32_t type[kItemsPerEvent] = {}, count[kItemsPerEvent] = {};
    for (int i = 0; i < n && i < kItemsPerEvent; ++i) { type[i] = r.U16(); count[i] = r.U32(); }
    if (!r.ok() || n > kItemsPerEvent) return;
    ++s_rx;
    const uint32_t id = in.ev.netId;
    if (SeenBefore(in.peer, seq)) {
        ++s_dup;
        LOGI("[Rewards] plunder from peer %u seq %u ship %08X: a duplicate, not applied host %llu us\n", in.peer, seq, id,
             (unsigned long long)net::HostNowUs());
        return;
    }
    const uint32_t age = sdk::naval::pvp::LocalHitAgeMs(id);
    const bool eligible = id && age <= g_windowMs.load(std::memory_order_acquire);
    char ages[24]; if (age == 0xFFFFFFFFu) strcpy_s(ages, "none"); else sprintf_s(ages, "%u ms ago", age);
    if (!eligible) {
        ++s_notEligible;
        LOGI("[Rewards] plunder from peer %u seq %u ship %08X test %u: eligible 0 (our hit %s), %u item(s) not granted host %llu us\n", in.peer, seq,
             id, (unsigned)(flags & 1), ages, (unsigned)n, (unsigned long long)net::HostNowUs());
        return;
    }
    for (int i = 0; i < n; ++i) {
        uint32_t before = 0, after = 0;
        const bool rb = er::Count(type[i], &before);
        const bool ok = er::Grant(type[i], count[i]);
        const bool ra = er::Count(type[i], &after);
        if (ok) ++s_granted; else ++s_grantFail;
        LOGI("[Rewards] plunder from peer %u seq %u ship %08X test %u: eligible 1 (our hit %s) type %u count %u granted %d before %u after %u read %d host %llu us\n",
             in.peer, seq, id, (unsigned)(flags & 1), ages, type[i], count[i], ok ? 1 : 0, before, after, (rb && ra) ? 1 : 0,
             (unsigned long long)net::HostNowUs());
        if (ok && rb) Expect(in.peer, seq, type[i], count[i], before);
    }
}

// The give lands later than its call (S-rewards run 1: "after" equalled "before" on all 13 grants, and each next grant's
// "before" was exactly +count): the count is read again on later ticks until it moves, up to kLandUs.
void CheckLandings(uint64_t nowUs) {
    for (Landing& l : g_land) {
        if (!l.used) continue;
        if (!l.startUs) l.startUs = nowUs;
        uint32_t now = 0;
        const bool rd = er::Count(l.type, &now);
        const bool moved = rd && now != l.before;
        if (!moved && nowUs - l.startUs < kLandUs) continue;
        const bool good = moved && now - l.before == l.count;
        if (good) ++s_landed; else ++s_landBad;
        LOGI("[Rewards] plunder from peer %u seq %u landed %d: type %u count %u before %u now %u read %d after %llu ms host %llu us\n", l.peer, l.seq,
             good ? 1 : 0, l.type, l.count, l.before, now, rd ? 1 : 0, (unsigned long long)((nowUs - l.startUs) / 1000),
             (unsigned long long)net::HostNowUs());
        // 2026-12-08: S-capture runs 3, 5: crew (56) "before 20 now 20" - the engine caps crew at its max (sub_1B49500
        // grants only while count < max, sub_19DB9F0). A separate line, so the landed line keeps its shape.
        uint32_t mx = 0;
        if (!good && er::Max(l.type, &mx)) LOGI("[Rewards] plunder seq %u type %u not landed: now %u max %u%s\n", l.seq, l.type, now, mx,
                                                rd && now >= mx ? " (at the engine's max)" : "");
        l.used = false;
    }
}

// ---- DevTools: the two arms of the sink rule and the plunder relay -------------------------------------------------
#ifdef AC4COOP_DEVTOOLS
struct Target { uint32_t netId; uint32_t index; bool hostHits; };
Target   g_tgt[96]; int g_tgtN = 0;
void*    g_gcl[sdk::naval::pvp::kSlots] = {}; void* g_gclOf[sdk::naval::pvp::kSlots] = {}; uint64_t g_gclTry[sdk::naval::pvp::kSlots] = {};
uint64_t g_hostHitUs = 0, g_plTestUs = 0; uint32_t g_hostHits = 0, g_plTests = 0;

Target* FindTarget(uint32_t id) { for (int i = 0; i < g_tgtN; ++i) if (g_tgt[i].netId == id) return &g_tgt[i]; return nullptr; }

void* GclOf(int slot, void* ent, uint64_t nowUs) {
    if (g_gclOf[slot] != ent) { g_gclOf[slot] = ent; g_gcl[slot] = nullptr; g_gclTry[slot] = 0; }
    if (!g_gcl[slot] && nowUs - g_gclTry[slot] >= 1000000) { g_gclTry[slot] = nowUs; g_gcl[slot] = sdk::naval::ship::Logic(ent); }
    return g_gcl[slot];
}

// Host: a target is an AI ship whose last attacker is a partner's ghost (the guest's relayed hit); targets are numbered in
// the order seen and the host hits the even ones only (the odd ones are the rule's control arm).
void TrackTargets(uint64_t nowUs) {
    for (int s = 0; s < sdk::naval::pvp::kSlots; ++s) {
        uint32_t id = 0; void* ent = sdk::naval::pvp::AiEntity(s, &id);
        if (!ent || !id || FindTarget(id)) continue;
        void* gcl = GclOf(s, ent, nowUs);
        if (!gcl) continue;
        const uint32_t att = (uint32_t)(uintptr_t)mem::HandleObject((const void*)(uintptr_t)mem::ReadOr<uint32_t>((uintptr_t)gcl + 0x5D0, 0));
        bool ghost = false;
        for (uint8_t q = 1; q < net::kMaxPeers && att; ++q) if ((uint32_t)(uintptr_t)peership::GhostEntity(q) == att) ghost = true;
        if (!ghost || g_tgtN >= 96) continue;
        Target& t = g_tgt[g_tgtN]; t.netId = id; t.index = (uint32_t)g_tgtN; t.hostHits = (g_tgtN % 2) == 0; ++g_tgtN;
        LOGI("[Rewards] dev target %08X #%u host hits %d host %llu us\n", id, t.index, t.hostHits ? 1 : 0, (unsigned long long)net::HostNowUs());
    }
}

sdk::naval::pvp::Hit DevHit(const float at[3], const float from[3], float damage, uint32_t volley) {   // as sync/ships TestHit
    sdk::naval::pvp::Hit t{};
    float d[3] = { at[0] - from[0], at[1] - from[1], 0.0f };
    const float l = sqrtf(d[0] * d[0] + d[1] * d[1]);
    for (int k = 0; k < 3; ++k) { t.pos[k] = at[k]; t.dir[k] = l > 0.5f ? d[k] / l : 0.0f; t.normal[k] = -t.dir[k]; }
    t.pos[2] += 2.0f;
    t.collided = 7; t.ammo = 12; t.crewSide = -1; t.flags = 4; t.damage = damage; t.modifier = 1.0f; t.volley = volley;
    return t;
}

// Guest: a real engine hit by our own Jackdaw (100 % of max, override) on one bound hull, sticky while it floats: the
// pvp detour records it as ours and captures it for the host (the path a real cannon hit takes), unlike
// Dev.NavalTestHitSec, which sends a synthetic relay without a local event
uint64_t g_guestHitUs = 0; uint32_t g_guestTarget = 0, g_guestHits = 0;
void GuestHit(uint64_t nowUs) {
    const int sec = Cfg().devRewardGuestHitSec;
    if (sec <= 0) return;
    if (!g_guestHitUs) g_guestHitUs = nowUs;
    if (nowUs - g_guestHitUs < (uint64_t)sec * 1000000) return;
    g_guestHitUs = nowUs;
    void* mine = sdk::naval::ship::PlayerShip();
    float me[3], q[4];
    if (!mine || !sdk::naval::ship::Pose(mine, me, q)) return;
    void* best = nullptr; void* bestGcl = nullptr; uint32_t bestId = 0; float bestD = 1000.0f * 1000.0f, bp[3] = {}, bmx = 0.0f, bhp = 0.0f;
    for (int s = 0; s < sdk::naval::pvp::kSlots; ++s) {
        void* gcl = nullptr; uint32_t id = 0; void* ent = sdk::naval::pvp::ReplicaShip(s, &gcl, &id);
        float hp = -1.0f, mx = -1.0f, p[3], pq[4];
        if (!ent || !gcl || !sdk::naval::pvp::ShipHull(gcl, ent, &hp, &mx, nullptr) || hp <= 0.0f || mx <= 0.0f || !sdk::naval::ship::Pose(ent, p, pq)) continue;
        const float d = (p[0] - me[0]) * (p[0] - me[0]) + (p[1] - me[1]) * (p[1] - me[1]);
        if (id == g_guestTarget) { best = ent; bestGcl = gcl; bestId = id; memcpy(bp, p, sizeof(bp)); bmx = mx; bhp = hp; break; }   // sticky
        if (d < bestD) { bestD = d; best = ent; bestGcl = gcl; bestId = id; memcpy(bp, p, sizeof(bp)); bmx = mx; bhp = hp; }
    }
    if (!best) return;
    g_guestTarget = bestId;
    // 100 % of the host's max (amendment 1, S-rewards run 1: our bound hull's own max read 10.0 where the host's is 350.0,
    // so the hits did 10 and no ship sank by a ghost hit in S)
    if (const float hm = ships::HostMaxHull(bestId); hm > 0.0f) bmx = hm;
    const bool ok = sdk::naval::pvp::Apply(best, mine, DevHit(bp, me, bmx, 0x7E5D0000u + (++g_guestHits)), false);
    LOGI("[Rewards] dev guest hit ship %08X hull %.1f/%.1f ok %d host %llu us\n", bestId, bhp, bmx, ok ? 1 : 0, (unsigned long long)net::HostNowUs());
    (void)bestGcl;
}

void DevTick(uint64_t nowUs) {
    const bool host = net::IsHost();
    if (!host) GuestHit(nowUs);
    if (host && (Cfg().devRewardHostHitSec > 0 || Cfg().devRewardPlunderTestSec > 0)) TrackTargets(nowUs);
    // the host's own hit (a real engine event, our Jackdaw as the attacker) on the newest even target
    if (const int sec = Cfg().devRewardHostHitSec; host && sec > 0) {
        if (!g_hostHitUs) g_hostHitUs = nowUs;
        if (nowUs - g_hostHitUs >= (uint64_t)sec * 1000000) {
            g_hostHitUs = nowUs;
            void* mine = sdk::naval::ship::PlayerShip();
            float me[3], q[4];
            for (int i = g_tgtN - 1; i >= 0 && mine && sdk::naval::ship::Pose(mine, me, q); --i) {
                if (!g_tgt[i].hostHits) continue;
                void* ent = nullptr; void* gcl = nullptr;
                for (int s = 0; s < sdk::naval::pvp::kSlots && !ent; ++s) {
                    uint32_t id = 0; void* e = sdk::naval::pvp::AiEntity(s, &id);
                    if (e && id == g_tgt[i].netId) { ent = e; gcl = GclOf(s, e, nowUs); }
                }
                float hp = -1.0f, mx = -1.0f, p[3], pq[4];
                if (!ent || !gcl || !sdk::naval::pvp::ShipHull(gcl, ent, &hp, &mx, nullptr) || hp <= 0.0f || !sdk::naval::ship::Pose(ent, p, pq)) continue;
                const bool ok = sdk::naval::pvp::Apply(ent, mine, DevHit(p, me, 0.01f * mx, 0x7E5C0000u + (++g_hostHits)));
                LOGI("[Rewards] dev host hit ship %08X (target #%u) hull %.1f/%.1f ok %d host %llu us\n", g_tgt[i].netId, g_tgt[i].index, hp, mx,
                     ok ? 1 : 0, (unsigned long long)net::HostNowUs());
                break;
            }
        }
    }
    // a synthetic plunder of 100 reales (inventory type 1, ActionMoney's), sent twice: host -> alternately the guest's
    // newest target (it hit it) and a streamed ship it never engaged; guest -> the ship it hit last
    if (const int sec = Cfg().devRewardPlunderTestSec; sec > 0) {
        if (!g_plTestUs) g_plTestUs = nowUs;
        if (nowUs - g_plTestUs < (uint64_t)sec * 1000000) return;
        g_plTestUs = nowUs;
        const uint32_t type[1] = { 1 }, count[1] = { 100 };
        uint32_t id = 0;
        if (!host) { uint32_t age = 0; id = sdk::naval::pvp::NewestLocalHit(&age); }
        else if (g_plTests % 2 == 0) { if (g_tgtN) id = g_tgt[g_tgtN - 1].netId; }
        else {
            for (int s = 0; s < sdk::naval::pvp::kSlots && !id; ++s) {
                uint32_t sid = 0; void* e = sdk::naval::pvp::AiEntity(s, &sid);
                if (e && sid && !FindTarget(sid)) id = sid;
            }
        }
        ++g_plTests;
        if (id) SendPlunder(id, type, count, 1, true, 2, host ? (g_plTests % 2 ? "dev test (engaged)" : "dev test (control)") : "dev test");
    }
}
#endif

uint64_t g_statsUs = 0;
void Tick(void*, uint64_t nowUs) {
    for (uint8_t q = 0; q < net::kMaxPeers; ++q) er::SetGhostEntity(q, q == net::SelfId() ? nullptr : peership::GhostEntity(q));
    DrainGates();
    DrainPlunders(nowUs);
    CheckLandings(nowUs);
#ifdef AC4COOP_DEVTOOLS
    if (net::LivePeers() > 0) DevTick(nowUs);
#endif
    if (nowUs - g_statsUs >= kStatsUs) {
        g_statsUs = nowUs;
        LOGI("[Stats] rewards %s gates=%u swapped=%u ghostNoHit=%u ours=%u none=%u other=%u rolled=%u | plunders=%u sent=%u noShip=%u rx=%u granted=%u "
             "grantFail=%u dup=%u notEligible=%u landed=%u landBad=%u landLost=%u\n", net::IsHost() ? "host" : "guest", s_gates, s_swapped,
             s_ghostNoHit, s_local, s_none, s_other, s_rolled, s_plunders, s_sent, s_noShip, s_rx, s_granted, s_grantFail, s_dup, s_notEligible,
             s_landed, s_landBad, s_landLost);
    }
}

}  // namespace

void Init() {
    if (!Cfg().sharedRewards) return;
    if (!Cfg().naval) { LOGW("[Rewards] SharedRewards needs Naval=1 (the hit relay names who hit which ship): off\n"); return; }
    g_windowMs.store((uint32_t)(Cfg().sharedRewardsWindowSec > 0 ? Cfg().sharedRewardsWindowSec : 180) * 1000u, std::memory_order_release);
    if (!sdk::naval::pvp::InstallOnce()) { LOGE("[Rewards] ship damage handler detour refused: no hit record, off\n"); return; }
    sdk::naval::pvp::SetNoteHits(true);
    if (er::InstallDropGates(&Policy)) LOGI("[Rewards] sink: a partner's ghost counts as us in the drop gates (0x01205B30 / 0x01205E20) when we hit the ship within %d s\n",
                                            g_windowMs.load() / 1000);
    else LOGE("[Rewards] drop state enters refused: no shared sink drops\n");
    if (er::InstallPlunderTap()) LOGI("[Rewards] capture: the boarding plunder (0x017F50E0 -> 0x017F1310) is shared%s\n",
                                      Cfg().boarding ? "" : " (needs Boarding=1 to name the ship: not shared until then)");
    else LOGE("[Rewards] plunder transfer refused: no shared capture plunder\n");
    net::OnEventType(wire::kReward, &OnReward);
    tick::Register("rewards", 245, &Tick);
}

}  // namespace v2::rewards

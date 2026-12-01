// sync/travel (travel.h).
#include "travel.h"
#include "avatar.h"
#include "kinds.h"
#include "travel_wire.h"
#include "regroup.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/mapicon.h"
#include "../engine/travel.h"
#include "../net/net.h"

#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>

namespace v2::travel {
namespace {

namespace et = engine::travel;

constexpr uint64_t kStatsUs = 5000000, kFollowTtlUs = 60000000, kKeyCooldownUs = 2000000, kWaitLogUs = 5000000;
constexpr uint8_t  kIconIndex = 0x7D;   // sync/marker keys 0x7F (the body) and 0x7E (the ship) on its own entities
constexpr uint32_t kIconType = 0x29;    // the follow / escort marker (sync/marker)

// worldAtRx: the partner's world when its travel arrived; arrivedWorld: the first other world its poses named after that (a
// cross-world travel's arrival, whatever id the entry's TargetWorld handle carries)
struct Last { bool have = false; uint32_t seq = 0; uint8_t flags = 0; uint64_t refId = 0, worldId = 0, rxUs = 0, worldAtRx = 0, arrivedWorld = 0; char name[48] = {}; };
// The partner is still where its last fast travel took it: its world is that travel's TargetWorld id, or the world it
// arrived in after it.
bool StillThere(const Last& l, uint64_t pw) { return l.have && (l.worldId == pw || (l.arrivedWorld && l.arrivedWorld == pw)); }
struct Pending { bool on = false; uint8_t peer = 0; uint64_t refId = 0, sinceUs = 0, logUs = 0; int lastWhy = -1; };

bool     g_on = false;
std::atomic<int> g_mode{0};                 // [Coop] TravelFollow (DevTools may change it)
std::atomic<DWORD> g_tickThread{0};
std::atomic<uint32_t> g_txSeq{0}, s_sentDetour{0}, s_sendFail{0};
Last     g_last[net::kMaxPeers];
Pending  g_pend;
// A regroup's cross-world travel ends with the regroup's own press once the partner's body is here (S-travel run 1: the
// travel lands at the partner's fast-travel point; its ship had sailed 300 m from it in the 90 s before we arrived)
struct Chain { bool on = false; int peer = -1; uint64_t sinceUs = 0, fromWorld = 0, bodyUs = 0; };
Chain    g_chain;
constexpr uint64_t kChainUs = 90000000, kChainSettleUs = 3000000;
bool     g_keyDown = false, g_elsewhere[net::kMaxPeers] = {};
uint64_t g_lastKeyUs = 0, g_lastStatsUs = 0, g_world = 0, g_peerWorld[net::kMaxPeers] = {};
engine::mapicon::Key g_icon{};
void*    g_iconEnt = nullptr;
uint32_t g_iconGen = 0;
uint32_t s_seen = 0, s_sentTick = 0, s_rx = 0, s_go = 0, s_refused = 0, s_expired = 0, s_keys = 0, s_notices = 0, s_icons = 0;

uint8_t FlagsOf(uint32_t caller) {
    if (caller == 0x014BAFF3u) return 1;                          // the world map's loadFastTravel (sub_14BAF40)
    if (caller == 0x01A989F4u || caller == 0x01AAADBDu) return 2;  // ActionFastTravel (sub_1A989C0 / sub_1AAAD80)
    return 4;
}
const char* FlagName(uint8_t f) { return f == 1 ? "map" : f == 2 ? "script" : "other"; }

bool Send(const et::Seen& s) {
    travelwire::Travel t;
    t.refId = s.e.refId; t.worldId = s.e.worldId; t.seq = g_txSeq.fetch_add(1) + 1; t.flags = FlagsOf(s.caller);
    strncpy_s(t.name, s.e.name, travelwire::kNameMax);
    net::Event ev;
    travelwire::Encode(t, ev);
    return net::PostEvent(0xFE, ev);
}

// The detour's observer (any thread, before the travel runs). On the tick thread the event goes out now: the map's confirm
// is followed by the load, with no tick in between to send it from (net::PostEvent's single producer is that thread).
bool Observe(const et::Seen& s) {
    const bool tickThread = s.thread == g_tickThread.load(std::memory_order_acquire);
    const bool live = net::LivePeers() > 0, on = g_mode.load() >= 1;
    bool sent = false;
    if (on && live && tickThread) {
        sent = Send(s);
        if (sent) s_sentDetour.fetch_add(1); else s_sendFail.fetch_add(1);
    }
    LOGI("[Travel] our fast travel to '%s' ref %016llX world %016llX locked %u vt %08X caller %08X (%s) thread %u tick thread %d "
         "sent %d host %llu us\n", s.e.name, (unsigned long long)s.e.refId, (unsigned long long)s.e.worldId, s.e.locked, s.e.vt, s.caller,
         FlagName(FlagsOf(s.caller)), s.thread, tickThread ? 1 : 0, sent ? 1 : 0, (unsigned long long)net::HostNowUs());
    return sent;
}

void OnTravel(const net::InEvent& in) {
    if (in.ev.type != wire::kTravel || in.peer >= net::kMaxPeers) return;
    travelwire::Travel t;
    if (!travelwire::Decode(in.ev, t)) { LOGW("[Travel] bad travel event from peer %u (len %u)\n", in.peer, in.ev.len); return; }
    Last l;
    l.refId = t.refId; l.worldId = t.worldId; l.seq = t.seq; l.flags = t.flags;
    strncpy_s(l.name, t.name, sizeof(l.name) - 1);
    l.have = true; l.rxUs = net::HostNowUs();
    { uint64_t w = 0; if (avatar::PeerWorld(in.peer, &w)) l.worldAtRx = w; }
    g_last[in.peer] = l; ++s_rx;
    const int mode = g_mode.load();
    LOGI("[Travel] peer %u fast-travels to '%s' ref %016llX world %016llX (seq %u, %s); follow mode %d host %llu us\n", in.peer, l.name,
         (unsigned long long)l.refId, (unsigned long long)l.worldId, l.seq, FlagName(l.flags), mode, (unsigned long long)l.rxUs);
    if (mode >= 2) { g_pend = Pending{}; g_pend.on = true; g_pend.peer = in.peer; g_pend.refId = l.refId; g_pend.sinceUs = l.rxUs; }
}

int FirstPeer() {
    for (int id = 0; id < net::kMaxPeers; ++id)
        if (id != net::SelfId() && net::PeerLive((uint8_t)id)) return id;
    return -1;
}

bool Refuse(const char* why, const char* what, int a = 0) {
    ++s_refused;
    LOGI("[Travel] go (%s) refused: %s (%d) host %llu us\n", why, what, a, (unsigned long long)net::HostNowUs());
    return false;
}

bool GoEntry(const et::Entry& e, int peer, const char* why, const char* how) {
    uint64_t pw = 0;
    const bool knowW = avatar::PeerWorld((unsigned char)peer, &pw);
    LOGI("[Travel] go (%s): to '%s' ref %016llX world %016llX (%s; ours %016llX, partner's %016llX%s, locked here %u) host %llu us\n", why,
         e.name, (unsigned long long)e.refId, (unsigned long long)e.worldId, how, (unsigned long long)g_world, (unsigned long long)pw,
         knowW ? "" : " unknown", e.locked, (unsigned long long)net::HostNowUs());
    if (!et::Go(e.ptr)) return Refuse(why, "no Travel trampoline");
    ++s_go;
    return true;
}

void Follow(uint64_t nowHost) {
    if (!g_pend.on) return;
    if (nowHost - g_pend.sinceUs > kFollowTtlUs) {
        ++s_expired; g_pend.on = false;
        LOGW("[Travel] follow of peer %u expired: not allowed for 60 s (last: %s) host %llu us\n", g_pend.peer, et::ReasonName(g_pend.lastWhy),
             (unsigned long long)nowHost);
        return;
    }
    const int why = et::Allowed();
    if (why) {
        if (why != g_pend.lastWhy || nowHost - g_pend.logUs >= kWaitLogUs) {
            g_pend.lastWhy = why; g_pend.logUs = nowHost;
            LOGI("[Travel] follow of peer %u waits: %s host %llu us\n", g_pend.peer, et::ReasonName(why), (unsigned long long)nowHost);
        }
        return;
    }
    g_pend.on = false;
    et::Entry e;
    if (!et::FindByRef(g_pend.refId, &e)) { Refuse("follow", "no entry with that reference here"); return; }
    GoEntry(e, g_pend.peer, "follow", "its destination");
}

bool GameHasFocus() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

void Notice(int peer, uint64_t pw, bool live) {
    const bool now = live && g_world && pw && pw != g_world;
    if (now == g_elsewhere[peer]) return;
    g_elsewhere[peer] = now; ++s_notices;
    if (!now) {
        LOGI("[Travel] notice: partner %d %s (ours %016llX) host %llu us\n", peer, pw == g_world ? "is in our world again" :
             "has no pose now (loading or gone)", (unsigned long long)g_world, (unsigned long long)net::HostNowUs());
        return;
    }
    const Last& l = g_last[peer];
    et::Entry e; int n = 0;
    const bool viaLast = StillThere(l, pw) && et::FindByRef(l.refId, &e);
    if (!viaLast) n = et::FindByWorld(pw, &e);
    const int a = et::Allowed();
    LOGI("[Travel] notice: partner %d is in another world %016llX (ours %016llX); its last fast travel '%s' (world %016llX); a way "
         "there: %s%s (%d entries into its world); its map entity here %p; fast travel now: %s host %llu us\n", peer, (unsigned long long)pw,
         (unsigned long long)g_world, l.have ? l.name : "-", (unsigned long long)l.worldId, viaLast ? "its destination " : n == 1 ? "the one entry " : "none",
         viaLast || n == 1 ? e.name : "", n, e.refEnt, et::ReasonName(a), (unsigned long long)net::HostNowUs());
}

// With PartnerMarker: the follow icon on the partner's destination's map entity while the partner is in another world.
void Icon(int peer, uint64_t pw) {
    void* want = nullptr;
    if (Cfg().partnerMarker && peer >= 0 && g_elsewhere[peer]) {
        const Last& l = g_last[peer];
        et::Entry e;
        if (StillThere(l, pw) && et::FindByRef(l.refId, &e)) want = e.refEnt;
    }
    if (want == g_iconEnt && (!want || g_iconGen == tick::WorldGen())) return;
    if (g_icon.cell) {
        engine::mapicon::Remove(&g_icon);
        LOGI("[Travel] destination icon removed (entity %p)\n", g_iconEnt);
    }
    g_iconEnt = nullptr;
    if (!want) return;
    if (engine::mapicon::Add(&g_icon, want, kIconIndex, kIconType)) {
        g_iconEnt = want; g_iconGen = tick::WorldGen(); ++s_icons;
        LOGI("[Travel] destination icon on the partner's fast-travel point (entity %p) host %llu us\n", want, (unsigned long long)net::HostNowUs());
    }
}

void Tick(void*, uint64_t nowUs) {
    g_tickThread.store(GetCurrentThreadId(), std::memory_order_release);
    const uint64_t host = net::HostNowUs();
    // our own travels the detour saw: those it could not send go now
    et::Seen s;
    while (et::Take(&s)) {
        ++s_seen;
        if (!s.sent && g_mode.load() >= 1 && net::LivePeers() > 0) {
            const bool ok = Send(s);
            if (ok) ++s_sentTick; else s_sendFail.fetch_add(1);
            LOGI("[Travel] our fast travel to '%s' sent from the tick %d host %llu us\n", s.e.name, ok ? 1 : 0, (unsigned long long)host);
        }
    }
    const uint64_t w = avatar::LocalWorld();
    if (w && w != g_world) {
        LOGI("[Travel] our world %016llX (was %016llX) host %llu us\n", (unsigned long long)w, (unsigned long long)g_world, (unsigned long long)host);
        g_world = w;
    }
    const int peer = FirstPeer();
    uint64_t pw = 0;
    const bool knowW = peer >= 0 && avatar::PeerWorld((unsigned char)peer, &pw);
    if (peer >= 0 && knowW && pw != g_peerWorld[peer]) {
        LOGI("[Travel] peer %d world %016llX (was %016llX), ours %016llX, same %d host %llu us\n", peer, (unsigned long long)pw,
             (unsigned long long)g_peerWorld[peer], (unsigned long long)g_world, pw == g_world ? 1 : 0, (unsigned long long)host);
        g_peerWorld[peer] = pw;
        Last& l = g_last[peer];
        if (l.have && !l.arrivedWorld && pw != l.worldAtRx) {
            l.arrivedWorld = pw;
            LOGI("[Travel] peer %d arrived from its fast travel to '%s' in world %016llX (the entry's TargetWorld %016llX: %s) host %llu us\n",
                 peer, l.name, (unsigned long long)pw, (unsigned long long)l.worldId, pw == l.worldId ? "equal" : "different", (unsigned long long)host);
        }
    }
    for (int id = 0; id < net::kMaxPeers; ++id)
        if (id != net::SelfId()) {
            uint64_t x = 0;
            const bool k = avatar::PeerWorld((unsigned char)id, &x);
            Notice(id, k ? x : 0, k && net::PeerLive((uint8_t)id));
        }
    Follow(host);
    const int key = Cfg().travelKey;
    const bool down = key > 0 && key < 256 && GameHasFocus() && (GetAsyncKeyState(key) & 0x8000) != 0;
    if (down && !g_keyDown && (!g_lastKeyUs || nowUs - g_lastKeyUs >= kKeyCooldownUs)) { g_lastKeyUs = nowUs; ++s_keys; GoToPartner("key"); }
    g_keyDown = down;
    Icon(peer, pw);
    if (g_chain.on) {
        float p[3] = {}, f[2] = {}; int ctx = 0; bool aboard = false;
        if (host - g_chain.sinceUs > kChainUs) {
            g_chain.on = false;
            LOGW("[Travel] regroup after the travel dropped: no partner body here within 90 s host %llu us\n", (unsigned long long)host);
        } else if (g_world && g_world != g_chain.fromWorld && avatar::PeerStand((unsigned char)g_chain.peer, p, f, &ctx, &aboard)) {
            if (!g_chain.bodyUs) g_chain.bodyUs = host;
            else if (host - g_chain.bodyUs >= kChainSettleUs) {   // let our own arrival settle (the regroup on foot wants context 4)
                g_chain.on = false;
                const bool ok = regroup::PressAfterTravel();
                LOGI("[Travel] arrived in the partner's world, its body here: the regroup's own press %s (our context %d) host %llu us\n",
                     ok ? "posted" : "refused (regroup off)", avatar::LocalContext(), (unsigned long long)host);
            }
        }
    }
    if (nowUs - g_lastStatsUs < kStatsUs) return;
    g_lastStatsUs = nowUs;
    float me[3] = {}, pp[3] = {};
    const bool haveMe = avatar::LocalPos(me), haveP = peer >= 0 && avatar::PeerPos((unsigned char)peer, pp);
    const bool same = knowW && g_world && pw == g_world;
    const float dist = same && haveMe && haveP ? hypotf(pp[0] - me[0], pp[1] - me[1]) : -1.0f;
    LOGI("[Stats] travel mode=%d world=%016llX peer=%d peerWorld=%016llX same=%d self=(%.1f, %.1f, %.1f) peerPos=(%.1f, %.1f, %.1f) dist=%.1f "
         "allowed=%d seen=%u sentDetour=%u sentTick=%u sendFail=%u rx=%u go=%u refused=%u expired=%u keys=%u notices=%u icons=%u pending=%d "
         "host %llu us\n", g_mode.load(), (unsigned long long)g_world, peer, (unsigned long long)pw, same ? 1 : 0, me[0], me[1], me[2], pp[0], pp[1],
         pp[2], dist, et::Allowed(), s_seen, s_sentDetour.load(), s_sentTick, s_sendFail.load(), s_rx, s_go, s_refused, s_expired, s_keys,
         s_notices, s_icons, g_pend.on ? 1 : 0, (unsigned long long)host);
}

}  // namespace

bool PartnerElsewhere() {
    if (!g_on) return false;
    const int peer = FirstPeer();
    return peer >= 0 && g_elsewhere[peer];
}

bool GoToPartner(const char* why) {
    if (!g_on) return false;
    const int peer = FirstPeer();
    if (peer < 0) return Refuse(why, "no partner");
    if (const int a = et::Allowed()) return Refuse(why, et::ReasonName(a), a);
    uint64_t pw = 0;
    const bool knowW = avatar::PeerWorld((unsigned char)peer, &pw);
    const Last& l = g_last[peer];
    et::Entry e;
    // its last destination while it is still in that world; else the one entry into its world (Havana has one; the open
    // sea has many, and none of them says where in it the partner is)
    bool ok = false;
    if (l.have && (!knowW || StillThere(l, pw)) && et::FindByRef(l.refId, &e)) ok = GoEntry(e, peer, why, "its last destination");
    else if (knowW) {
        const int n = et::FindByWorld(pw, &e);
        if (n == 1) ok = GoEntry(e, peer, why, "the one entry into its world");
        else if (n > 1) return Refuse(why, "its world has several fast-travel points and its last destination is not in it", n);
        else return Refuse(why, "no fast travel known to the partner's world");
    } else return Refuse(why, "no fast travel known to the partner's world");
    if (ok && strcmp(why, "regroup") == 0) { g_chain = Chain{}; g_chain.on = true; g_chain.peer = peer; g_chain.sinceUs = net::HostNowUs(); g_chain.fromWorld = g_world; }
    return ok;
}

void Init() {
    const int mode = Cfg().travelFollow;
    if (mode <= 0) {
        if (Cfg().travelKey > 0) LOGW("[Travel] TravelKey needs TravelFollow >= 1: off\n");
        return;
    }
    if (!et::Install(&Observe)) { LOGE("[Travel] FastTravelEntry::Travel detour refused: off\n"); return; }
    g_mode.store(mode);
    net::OnEventType(wire::kTravel, &OnTravel);
    tick::Register("travel", 306, &Tick);   // after avatar (300): this tick's world and positions
    g_on = true;
    LOGI("[Travel] on: mode %d (%s), key %d; our fast travels go to the partner (detour 0x01A91BC0)\n", mode,
         mode >= 2 ? "the partner's fast travels are followed at once" : "followed on the travel / regroup key", Cfg().travelKey);
}

#ifdef AC4COOP_DEVTOOLS
int DevCommand(int op, int arg, const char* name, unsigned long long refId) {
    if (!g_on) return -4;
    if (op == 1 || op == 5) {
        et::Entry e;
        if (op == 1 ? !et::FindByName(name, &e) : !et::FindByRef(refId, &e)) {
            LOGW("[Travel] dev travel: no entry %s '%s' ref %016llX (%d entries)\n", op == 1 ? "named" : "with", op == 1 && name ? name : "",
                 refId, et::Count());
            return -5;
        }
        LOGI("[Travel] dev travel to '%s' through the hooked Travel (announced like the map's confirm)\n", e.name);
        return et::GoAnnounced(e.ptr) ? 0 : -5;
    }
    if (op == 2) { g_mode.store(arg); g_pend.on = false; LOGI("[Travel] dev: follow mode %d\n", arg); return 0; }
    if (op == 3) { ++s_keys; return GoToPartner("dev key") ? 0 : -5; }
    if (op == 4) {
        const int n = et::Count();
        LOGI("[Travel] dev list: %d entries, fast travel now: %s\n", n, et::ReasonName(et::Allowed()));
        for (int i = 0; i < n; ++i) {
            et::Entry e;
            if (et::At(i, &e))
                LOGI("[Travel] entry %d '%s' ref %016llX world %016llX locked %u refEnt %p\n", i, e.name, (unsigned long long)e.refId,
                     (unsigned long long)e.worldId, e.locked, e.refEnt);
        }
        return 0;
    }
    return -3;
}
#endif

}  // namespace v2::travel

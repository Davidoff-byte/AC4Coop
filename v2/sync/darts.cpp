// sync/darts (darts.h).
#include "darts.h"
#include "kinds.h"
#include "owned.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../engine/darts.h"
#include "../engine/itemtable.h"
#include "../engine/world.h"
#include "../net/net.h"

namespace v2::darts {
namespace {

constexpr uint32_t kLineCap = 400;
constexpr uint64_t kStatsUs = 10000000;
uint32_t s_lines = 0, s_berserk = 0, s_sleep = 0, s_ours = 0, s_tx = 0, s_rx = 0, s_rxBody = 0, s_rxOwned = 0;
uint64_t g_lastStatsUs = 0;

bool g_observe = false;
int  g_unlock = 0;            // [Dev] ToolUnlock
bool g_unlockDone = false;
uint32_t g_unlockSig = 0, g_lastPoison = 0;

bool IsTool(int t) { return t == 18 || t == 19 || t == 20 || t == 21 || t == 25; }   // Blowpipe, its 3 darts, RopeDart (Enums.h)

// [Dev] ToolUnlock: 1 = log every PlayerWeapons entry with its progression state (whenever the list changes); 2 = also
// set Available (+0x11) on the existing progression entries of the blowpipe / darts / rope dart, once, as the game's
// ActionSetInventoryItemSettingsAvailable apply does (sub_10A84C0); entries with no progression data are not created.
void ToolUnlockTick() {
    if (!engine::itemtable::Find() || !engine::LocalPlayerEntity()) return;
    engine::itemtable::ToolEntry e[160];
    const int n = engine::itemtable::PlayerWeaponEntries(e, 160);
    if (n <= 0) return;
    uint32_t sig = 2166136261u;
    for (int i = 0; i < n; ++i) { sig = (sig ^ (uint32_t)e[i].id) * 16777619u; sig = (sig ^ (uint32_t)(e[i].type + 1)) * 16777619u; sig = (sig ^ e[i].available) * 16777619u; }
    if (sig != g_unlockSig) {
        g_unlockSig = sig;
        int tools = 0, noData = 0;
        for (int i = 0; i < n; ++i) {
            if (IsTool(e[i].type)) ++tools;
            if (!e[i].data) ++noData;
            LOGI("[ToolUnlock] entry %d item %016llX entity %p type %d progression %08X new %u available %u%s\n", i, (unsigned long long)e[i].id,
                 e[i].ent, e[i].type, e[i].data, e[i].isNew, e[i].available, IsTool(e[i].type) ? " (tool)" : "");
        }
        LOGI("[ToolUnlock] %d PlayerWeapons entries: tools %d (by loaded entity), no progression entry %d, unloaded %d\n", n, tools, noData,
             [&] { int u = 0; for (int i = 0; i < n; ++i) if (!e[i].ent) ++u; return u; }());
    }
    if (g_unlock < 2 || g_unlockDone) return;
    g_unlockDone = true;
    int set = 0;
    for (int i = 0; i < n; ++i) {
        if (!IsTool(e[i].type)) continue;
        if (!e[i].data) { LOGW("[ToolUnlock] type %d item %016llX: no progression entry; not created (sub_116CB60 not called)\n", e[i].type, (unsigned long long)e[i].id); continue; }
        if (e[i].available) continue;
        if (mem::Vtable((void*)(uintptr_t)e[i].data) != 0x0269B930u) { LOGW("[ToolUnlock] progression %08X is not an InventoryItemData (vt 0x0269B930): skipped\n", e[i].data); continue; }
        *(volatile uint8_t*)(uintptr_t)(e[i].data + 0x11) = 1;   // as sub_10A84C0: data + 0x11 = the action's Available
        ++set;
        LOGI("[ToolUnlock] type %d item %016llX: Available 0 -> %u (progression %08X)\n", e[i].type, (unsigned long long)e[i].id,
             mem::ReadOr<uint8_t>(e[i].data + 0x11, 0), e[i].data);
    }
    LOGI("[ToolUnlock] set Available on %d tool entr%s (this is saved progression state if the game saves)\n", set, set == 1 ? "y" : "ies");
}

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
    if (g_unlock) ToolUnlockTick();
    if (!g_observe) return;
    const engine::darts::EventStats es = engine::darts::Events();
    if (es.poisonDart != g_lastPoison && s_lines < kLineCap) {
        ++s_lines;
        LOGI("[Dart] PoisonDartEvent built x%u (total %u), last from %08X host %llu us\n", es.poisonDart - g_lastPoison, es.poisonDart,
             (unsigned)es.lastCaller, (unsigned long long)net::HostNowUs());
        g_lastPoison = es.poisonDart;
    }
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
    g_unlock = Cfg().devToolUnlock;
    g_observe = Cfg().dartObserve != 0;
    if (g_observe && !engine::darts::InstallWatch()) {
        LOGE("[Dart] both reaction hooks refused (0x01986CC0 / 0x01763900 differ): DartObserve off\n");
        g_observe = false;
    }
    if (!g_observe && !g_unlock) return;
    if (g_observe) net::OnEventType(wire::kDartHit, &OnHit);
    tick::Register("darts", 266, &Tick);
    if (g_observe) LOGI("[Dart] observe on: berserk / sleep reactions are logged; ours on a synced guard go to every peer (nothing is applied)\n");
    if (g_unlock) LOGI("[ToolUnlock] %d: %s\n", g_unlock, g_unlock >= 2 ? "list + set Available on the tool entries once" : "list only");
}

}  // namespace v2::darts

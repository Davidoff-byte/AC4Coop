// sync/darts (darts.h).
#include "darts.h"
#include <windows.h>
#include "kinds.h"
#include "owned.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../sdk/combat.h"
#include "../sdk/player.h"
#include "../sdk/world.h"
#include "../net/net.h"

#include <cstdio>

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

bool GameHasFocus() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

// [Dev] ToolGrantKey (person-attended): each press adds every item of category ToolGrantCat not held, each id once per session.
bool g_grantDown = false;
uint64_t g_granted[16] = {}; int g_grantedN = 0;
uint32_t s_grantPress = 0, s_grantAdd = 0;
bool AlreadyGranted(uint64_t id) { for (int i = 0; i < g_grantedN; ++i) if (g_granted[i] == id) return true; return false; }

void LogSelector(const char* when) {
    int t, w, st, sw;
    if (!sdk::player::rewards::Selector(&t, &w, &st, &sw)) { LOGI("[ToolGrant] selector %s: no player owner\n", when); return; }
    LOGI("[ToolGrant] selector %s: current tool %d (status %d; 4 RopeDart, 16-18 Blowpipe darts, 0 Nothing) weapon %d (status %d) host %llu us\n",
         when, t, st, w, sw, (unsigned long long)net::HostNowUs());
}

void ToolGrantPress() {
    LogSelector("before");
    ++s_grantPress;
    const int cat = Cfg().devToolGrantCat;
    if (cat == 2 || cat <= 0) { LOGW("[ToolGrant] press %u refused: ToolGrantCat %d (2 = every weapon, never granted)\n", s_grantPress, cat); return; }
    static sdk::player::items::ListItem all[2048];
    int total = 0;
    const int na = sdk::player::items::AllItems(all, 2048, &total);
    int seen = 0;
    for (int i = 0; i < na; ++i) {
        if (!all[i].loaded || (int)all[i].category != cat) continue;
        bool dup = false;
        for (int j = 0; j < i; ++j) if (all[j].id == all[i].id) { dup = true; break; }
        if (dup) continue;
        ++seen;
        const uint32_t* slot = sdk::player::items::ListSlot(all[i].id);
        const int before = sdk::player::rewards::HasItem(slot);
        if (AlreadyGranted(all[i].id) || before != 0 || g_grantedN >= 16) {
            LOGI("[ToolGrant] item %016llX cat %u sub %u name %08X: have %d, %s; not added\n", (unsigned long long)all[i].id, all[i].category,
                 all[i].subCategory, all[i].itemName, before, AlreadyGranted(all[i].id) ? "granted already this session" : before ? "held" : "cap 16");
            continue;
        }
        g_granted[g_grantedN++] = all[i].id;
        const bool ok = sdk::player::rewards::GrantItem(slot, 1);
        const int after = sdk::player::rewards::HasItem(slot);
        if (ok) ++s_grantAdd;
        LOGI("[ToolGrant] item %016llX cat %u sub %u name %08X locked %u: have %d -> add (sub_17F11E0 slot %p) %s -> have %d host %llu us\n",
             (unsigned long long)all[i].id, all[i].category, all[i].subCategory, all[i].itemName, all[i].locked, before, (const void*)slot,
             ok ? "called" : "refused (no player cell)", after, (unsigned long long)net::HostNowUs());
    }
    LogSelector("after");
    LOGI("[ToolGrant] press %u: category %d, %d items (of %d listed), %u added this session\n", s_grantPress, cat, seen, total, s_grantAdd);
}

bool IsTool(int t) { return t == 18 || t == 19 || t == 20 || t == 21 || t == 25; }   // Blowpipe, its 3 darts, RopeDart (Enums.h)

// [Dev] ToolUnlock (a measurement since 2026-12-13 arm 0): logs every PlayerWeapons entry with its settings (category,
// subcategory, ItemName id, Locked / InitialLocked / StoreInInventory), its progression entry (none = the reader's default,
// available) and its category entry, whenever the list changes, plus one line per (category, subcategory) with the loaded
// WeaponTypes in it, so the unloaded tools can be told apart. No write: Available is not the lock (itemtable.h).
void ToolUnlockTick() {
    if (!sdk::player::items::Find() || !sdk::world::LocalPlayerEntity()) return;
    static sdk::player::items::ToolEntry e[160];
    sdk::player::items::ProgressionStats ps{};
    const int n = sdk::player::items::PlayerWeaponEntries(e, 160, &ps);
    if (n <= 0) return;
    uint32_t sig = 2166136261u;
    for (int i = 0; i < n; ++i) {
        sig = (sig ^ (uint32_t)e[i].id) * 16777619u; sig = (sig ^ (uint32_t)(e[i].type + 1)) * 16777619u;
        sig = (sig ^ (e[i].available | e[i].locked << 1 | (e[i].catAvail + 1) << 2)) * 16777619u;
    }
    if (sig == g_unlockSig) return;
    g_unlockSig = sig;
    int unloaded = 0, noSettings = 0, locked = 0, entries = 0;
    for (int i = 0; i < n; ++i) {
        const auto& t = e[i];
        if (!t.ent) ++unloaded;
        if (!t.settingsLoaded) ++noSettings;
        if (t.locked) ++locked;
        if (t.data) ++entries;
        LOGI("[ToolUnlock] entry %d item %016llX entity %p type %d | settings %s cat %u sub %u name %08X locked %u initialLocked %u store %u"
             " | progression %s new %u available %u | category entry %d%s\n",
             i, (unsigned long long)t.id, t.ent, t.type, t.settingsLoaded ? "loaded" : "NOT loaded", t.category, t.subCategory, t.itemName,
             t.locked, t.initialLocked, t.storeInInventory, t.data ? "entry" : "none (default)", t.isNew, t.available, t.catAvail,
             IsTool(t.type) ? " (tool)" : "");
    }
    // one line per (category, subcategory): how many entries, how many loaded, their WeaponTypes
    bool done[160] = {};
    for (int i = 0; i < n; ++i) {
        if (done[i]) continue;
        int cnt = 0, ld = 0, lk = 0; char types[96] = ""; int o = 0;
        for (int j = i; j < n; ++j) {
            if (done[j] || e[j].category != e[i].category || e[j].subCategory != e[i].subCategory) continue;
            done[j] = true; ++cnt; if (e[j].locked) ++lk;
            if (e[j].ent) { ++ld; if (o < 88) o += sprintf_s(types + o, sizeof(types) - o, " %d", e[j].type); }
        }
        // The inventory count of this category (sub_19DB9B0 via engine/rewards, live-proven for 1 and 56): the inventory type is
        // the settings' Category (sub_1B0E010 tests settings+0x18 == 51 / 56; ActionSavePirates grants type 56 = crew).
        uint32_t have = 0, max = 0;
        const bool hc = sdk::player::rewards::Count(e[i].category, &have);
        const int sc = sdk::player::rewards::LastQueryStep();
        const bool hm = sdk::player::rewards::Max(e[i].category, &max);
        const int sm = sdk::player::rewards::LastQueryStep();
        LOGI("[ToolUnlock] group cat %u sub %u: %d entries, %d loaded (types%s), %d locked | inventory count %s%u max %s%u (steps %d/%d)\n",
             e[i].category, e[i].subCategory, cnt, ld, o ? types : " none", lk, hc ? "" : "?", have, hm ? "" : "?", max, sc, sm);
    }
    LOGI("[ToolUnlock] %d PlayerWeapons entries: unloaded %d, settings not loaded %d, locked %d, progression entries %d | progression list "
         "mgr %08X +0x218 %08X count %u, category list +0x20C %08X count %u\n", n, unloaded, noSettings, locked, entries, ps.mgr, ps.list,
         ps.count, ps.catList, ps.catCount);
    // every item (InventoryItemList), grouped by (category, subcategory), with a few item ids and name ids per group
    static sdk::player::items::ListItem all[2048];
    int total = 0;
    const int na = sdk::player::items::AllItems(all, 2048, &total);
    static bool adone[2048];
    for (int i = 0; i < na; ++i) adone[i] = false;
    int groups = 0;
    for (int i = 0; i < na; ++i) {
        if (adone[i]) continue;
        int cnt = 0, lk = 0, il = 0, nl = 0; char ex[160] = ""; int o = 0;
        for (int j = i; j < na; ++j) {
            if (adone[j] || all[j].category != all[i].category || all[j].subCategory != all[i].subCategory || all[j].loaded != all[i].loaded) continue;
            adone[j] = true; ++cnt; if (all[j].locked) ++lk; if (all[j].initialLocked) ++il; if (!all[j].loaded) ++nl;
            if (cnt <= 4 && o < 150) o += sprintf_s(ex + o, sizeof(ex) - o, " %llX/%08X", (unsigned long long)all[j].id, all[j].itemName);
        }
        ++groups;
        uint32_t have = 0;
        const bool hc = all[i].loaded && sdk::player::rewards::Count(all[i].category, &have);
        LOGI("[ToolUnlock] list cat %u sub %u%s: %d items, %d locked, %d initialLocked | count %s%u (step %d) | e.g.%s\n", all[i].category,
             all[i].subCategory, all[i].loaded ? "" : " (settings NOT loaded)", cnt, lk, il, hc ? "" : "?", have,
             all[i].loaded ? sdk::player::rewards::LastQueryStep() : -1, ex);
    }
    LOGI("[ToolUnlock] InventoryItemList (ESS+0x40): %d items, %d read, %d groups\n", total, na, groups);
    if (g_unlock >= 2 && !g_unlockDone) {
        g_unlockDone = true;
        LOGW("[ToolUnlock] 2: no write any more (no progression entry = available by default, sub_116CC80); logged as 1\n");
    }
}

const char* KindName(uint8_t k) { return k == sdk::combat::darts::kBerserk ? "berserk" : k == sdk::combat::darts::kSleep ? "sleep" : "?"; }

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
    if (const int at = Cfg().devToolGrantAt; at > 0) {   // unattended once-per-session trigger (restored save copy)
        static uint64_t firstUs = 0, firedUs = 0; static bool fired = false, late = false;
        if (!firstUs) { int tot = 0; sdk::player::items::ListItem one[1]; if (sdk::player::items::AllItems(one, 1, &tot) > 0) { firstUs = nowUs;
            LOGI("[ToolGrant] item list read (%d items): the press runs in %d s\n", tot, at); } }
        if (firstUs && !fired && nowUs - firstUs >= (uint64_t)at * 1000000ull) { fired = true; firedUs = nowUs; LOGI("[ToolGrant] ToolGrantAt %d s: press\n", at); ToolGrantPress(); }
        if (fired && !late && nowUs - firedUs >= 5000000ull) { late = true; LogSelector("5 s after"); }
    }
    if (const int key = Cfg().devToolGrantKey; key > 0 && key < 256) {
        const bool down = GameHasFocus() && (GetAsyncKeyState(key) & 0x8000) != 0;
        if (down && !g_grantDown) ToolGrantPress();
        g_grantDown = down;
    }
    if (!g_observe) return;
    const sdk::combat::darts::EventStats es = sdk::combat::darts::Events();
    if (es.poisonDart != g_lastPoison && s_lines < kLineCap) {
        ++s_lines;
        LOGI("[Dart] PoisonDartEvent built x%u (total %u), last from %08X host %llu us\n", es.poisonDart - g_lastPoison, es.poisonDart,
             (unsigned)es.lastCaller, (unsigned long long)net::HostNowUs());
        g_lastPoison = es.poisonDart;
    }
    sdk::combat::darts::Hit h[16];
    const int n = sdk::combat::darts::Drain(h, 16);
    void* me = sdk::world::LocalPlayerEntity();
    for (int i = 0; i < n; ++i) {
        if (h[i].kind == sdk::combat::darts::kBerserk) ++s_berserk; else ++s_sleep;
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
    if (g_observe && !sdk::combat::darts::InstallWatch()) {
        LOGE("[Dart] both reaction hooks refused (0x01986CC0 / 0x01763900 differ): DartObserve off\n");
        g_observe = false;
    }
    const bool grant = (Cfg().devToolGrantKey > 0 && Cfg().devToolGrantKey < 256) || Cfg().devToolGrantAt > 0;
    if (!g_observe && !g_unlock && !grant) return;
    if (g_observe) net::OnEventType(wire::kDartHit, &OnHit);
    tick::Register("darts", 266, &Tick);
    if (g_observe) LOGI("[Dart] observe on: berserk / sleep reactions are logged; ours on a synced guard go to every peer (nothing is applied)\n");
    if (g_unlock) LOGI("[ToolUnlock] %d: list only (settings, progression, category; no write)\n", g_unlock);
    if (grant) LOGW("[ToolGrant] on: key %d / at %d s adds each item of category %d once (sub_17F11E0)\n", Cfg().devToolGrantKey, Cfg().devToolGrantAt, Cfg().devToolGrantCat);
}

}  // namespace v2::darts

// AC4Hotswap hosted by the co-op ASI (v2). Replaces hs_main.cpp (the standalone DllMain) in the co-op build.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include "hs_coop.h"
#include "hs_game.h"
#include "hs_panel.h"
#include "hs_match.h"
#include "hs_chars.h"
#include <vector>
#include "../v2/core/tick.h"
#include "../v2/core/paths.h"
#include "../v2/core/log.h"
#include "../v2/core/config.h"

namespace {
CRITICAL_SECTION g_logCs;
bool g_logInit = false;
const char* g_log = nullptr;

// [Dev] OutfitAt / GiveItemAt: one unattended give each per session, through the same game-thread queue as the panel.
struct DevGive {
    const char* tag; int atS; const char* query; int cat; hs::Op op;
    int state = 0;                 // 0 waiting, 1 queued, 2 fired (check pending), 3 done
    uint64_t sinceUs = 0, lastRefreshUs = 0, checkUs = 0;
    unsigned seqBefore = 0, swapsBefore = 0;
    uint32_t playerBefore = 0; int outfitBefore = -1; void* humanBefore = nullptr;
    char name[120] = {}; uint32_t data = 0; int icat = -1, isub = -1;
};
DevGive g_dev[2] = {
    {"Outfit", 0, nullptr, 0x26, hs::Op::Add},
    {"GiveItem", 0, nullptr, -1, hs::Op::Add},
};
uint64_t g_firstUs = 0;

void DevFail(DevGive& d, const char* why) {
    LOGW("[Dev] %s FAIL: '%s' %s\n", d.tag, d.query, why);
    hs::LogLine("[Dev] %s FAIL: '%s' %s", d.tag, d.query, why);
    d.state = 3;
}

void DevStep(DevGive& d, uint64_t nowUs) {
    if (d.state == 3 || d.atS <= 0 || !d.query || !d.query[0]) return;
    if (nowUs - g_firstUs < (uint64_t)d.atS * 1000000ull) return;
    if (d.state == 0) {
        if (!d.sinceUs) d.sinceUs = nowUs;
        const hs::Snapshot s = hs::GetSnapshot();
        if (!s.ok || s.items.empty()) {
            if (nowUs - d.sinceUs > 15000000ull) { DevFail(d, s.version ? s.why : "no item list after 15 s"); return; }
            if (nowUs - d.lastRefreshUs > 1000000ull) { d.lastRefreshUs = nowUs; hs::Request(hs::Op::Refresh); }
            return;
        }
        std::vector<hs::MatchRow> rows; rows.reserve(s.items.size());
        for (const auto& it : s.items) rows.push_back(hs::MatchRow{it.name.c_str(), it.data, it.cat});
        const int k = hs::MatchItem(rows.data(), (int)rows.size(), d.query, d.cat);
        if (k < 0) {
            char why[96]; _snprintf_s(why, _TRUNCATE, "matches no %s row (%u items listed)", d.cat >= 0 ? "outfit" : "item", (unsigned)s.items.size());
            DevFail(d, why); return;
        }
        const hs::Item& it = s.items[k];
        strncpy_s(d.name, it.name.c_str(), _TRUNCATE); d.data = it.data; d.icat = it.cat; d.isub = it.sub;
        d.seqBefore = hs::LastAdd().seq; d.swapsBefore = v2::tick::PlayerSwaps(); d.humanBefore = v2::tick::PlayerHuman();
        d.playerBefore = s.player; d.outfitBefore = s.currentOutfit;
        hs::Request(d.op, d.data, 1);
        d.state = 1; d.sinceUs = nowUs;
        LOGI("[Dev] %s queued: '%s' -> %s (cat %d sub %d, row %08X)%s\n", d.tag, d.query, d.name, d.icat, d.isub, d.data,
             d.op == hs::Op::AddRebuild ? " + rebuild" : "");
        return;
    }
    if (d.state == 1) {
        const hs::AddResult r = hs::LastAdd();
        if (r.seq == d.seqBefore) {
            if (nowUs - d.sinceUs > 5000000ull) DevFail(d, "queued, but the game thread did not run it in 5 s");
            return;
        }
        const char* verdict = r.called && r.ok ? "PASS" : "FAIL";
        const char* why = !r.called ? " (no inventory owner resolves to the player: nothing given)" : !r.ok ? " (exception in the game's inventory add)" : "";
        LOGI("[Dev] %s fired: %s cat %d sub %d row %08X, player %08X -> %s%s\n", d.tag, d.name, d.icat, d.isub, d.data, r.player, verdict, why);
        hs::LogLine("[Dev] %s fired: %s -> %s%s", d.tag, d.name, verdict, why);
        d.state = r.called && r.ok ? 2 : 3; d.checkUs = nowUs + 3000000ull;
        return;
    }
    if (d.state == 2 && nowUs >= d.checkUs) {
        const hs::Snapshot s = hs::GetSnapshot();
        LOGI("[Dev] %s check 3 s later: player entity %08X -> %08X, player human %p -> %p, swaps %u -> %u, CurrentPlayerOutfit %d -> %d\n",
             d.tag, d.playerBefore, s.player, d.humanBefore, v2::tick::PlayerHuman(), d.swapsBefore, v2::tick::PlayerSwaps(), d.outfitBefore,
             s.currentOutfit);
        d.state = 3;
    }
}

void HotswapTick(void*, uint64_t nowUs) {
    hs::PumpTick();
    if (!g_firstUs) g_firstUs = nowUs;
    DevStep(g_dev[0], nowUs);
    DevStep(g_dev[1], nowUs);
    hs_chars::Tick(nowUs);
}
char g_logLeaf[64];
}  // namespace

namespace hs {
void HsFileLog(const char* line) {
    if (!g_logInit) return;
    EnterCriticalSection(&g_logCs);
    FILE* f = nullptr;
    if (fopen_s(&f, g_log, "a") == 0 && f) { fputs(line, f); fputc('\n', f); fclose(f); }
    LeaveCriticalSection(&g_logCs);
}
}  // namespace hs

namespace hs_coop {
void Init() {
    const char* ini = Paths::Ini();
    if (!v2::Cfg().hotswapEnabled) { LOGI("[Hotswap] off ([Hotswap] Enabled=0)\n"); return; }
    if (GetModuleHandleA("AC4Hotswap.asi")) {   // the standalone plugin is also loaded: two panels, two Present hooks
        LOGW("[Hotswap] the standalone AC4Hotswap.asi is loaded too - the built-in panel stays off (remove that file)\n");
        return;
    }
    // Kamzik123's AC4BFCommunityPatches: its core loads modules\*.dll; the Cheats module patches the Human update 0x016FAACD
    // (the co-op tick's site; tick.cpp names it if it got there first) and its "Override outfit" writes the same narrative
    // player builder as our Characters tab (ActionSetPlayerEntityBuilder mode 0).
    if (GetModuleHandleA("CommunityPatches.dll"))
        LOGW("[Hotswap] AC4BFCommunityPatches is loaded%s - its Cheats module and the co-op tick both patch 0x016FAACD, and its "
             "outfit override writes the same player builder as the Characters tab\n", GetModuleHandleA("Cheats.dll") ? " with its Cheats module" : "");
    // per process: two copies run from one install share the log directory (live 2026-12-13: the guest truncated the host's log)
    _snprintf_s(g_logLeaf, _TRUNCATE, "AC4Hotswap.%lu.log", GetCurrentProcessId());
    g_log = Paths::LogPath(g_logLeaf);
    InitializeCriticalSection(&g_logCs);
    g_logInit = true;
    { FILE* f = nullptr; if (fopen_s(&f, g_log, "w") == 0 && f) { fputs("AC4Hotswap (co-op built-in) loaded\n", f); fclose(f); } }
    hs::UseHostPump();
    Hotswap_Init(ini);                                  // reads Key / Count; InstallPump patches nothing in host mode
    g_dev[0].atS = v2::Cfg().devOutfitAt; g_dev[0].query = v2::Cfg().devOutfit;
    g_dev[1].atS = v2::Cfg().devGiveItemAt; g_dev[1].query = v2::Cfg().devGiveItem;
    g_dev[1].op = v2::Cfg().devGiveRebuild ? hs::Op::AddRebuild : hs::Op::Add;
    for (const DevGive& d : g_dev)
        if (d.atS > 0 && d.query[0]) LOGI("[Dev] %s armed: '%s' at %d s after the first in-world tick%s\n", d.tag, d.query, d.atS,
                                          d.op == hs::Op::AddRebuild ? " (+ rebuild)" : "");
    {
        hsenv::DevCfg dev;
        dev.controlAt = v2::Cfg().devCharControlAt; dev.wearAt = v2::Cfg().devCharWearAt;
        dev.wear = v2::Cfg().devCharWear; dev.restoreAt = v2::Cfg().devCharRestoreAt;
        hs_chars::Init(v2::Cfg().hotswapCharProbe != 0, v2::Cfg().hotswapCharSwap != 0, dev);
    }
    Hotswap_SetExtraTab("Characters", &hs_chars::Panel);
    v2::tick::Register("hotswap", 990, &HotswapTick);   // last in the tick: a player rebuild cannot pull the Human from under a module
    Overlay_Start();                                    // its own thread: waits for d3d11, then hooks Present
    LOGI("[Hotswap] on: key %d, actions from the co-op tick, panel from its own Present hook; log %s\n", Hotswap_Key(), g_log);
}
}  // namespace hs_coop

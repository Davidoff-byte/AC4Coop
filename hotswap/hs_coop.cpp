// AC4Hotswap hosted by the co-op ASI (v2). Replaces hs_main.cpp (the standalone DllMain) in the co-op build.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include "hs_coop.h"
#include "hs_game.h"
#include "hs_panel.h"
#include "../v2/core/tick.h"
#include "../v2/core/paths.h"
#include "../v2/core/log.h"
#include "../v2/core/config.h"

namespace {
CRITICAL_SECTION g_logCs;
bool g_logInit = false;
const char* g_log = nullptr;

void HotswapTick(void*, uint64_t) { hs::PumpTick(); }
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
    // per process: two copies run from one install share the log directory (live 2026-12-13: the guest truncated the host's log)
    _snprintf_s(g_logLeaf, _TRUNCATE, "AC4Hotswap.%lu.log", GetCurrentProcessId());
    g_log = Paths::LogPath(g_logLeaf);
    InitializeCriticalSection(&g_logCs);
    g_logInit = true;
    { FILE* f = nullptr; if (fopen_s(&f, g_log, "w") == 0 && f) { fputs("AC4Hotswap (co-op built-in) loaded\n", f); fclose(f); } }
    hs::UseHostPump();
    Hotswap_Init(ini);                                  // reads Key / Count; InstallPump patches nothing in host mode
    v2::tick::Register("hotswap", 990, &HotswapTick);   // last in the tick: a player rebuild cannot pull the Human from under a module
    Overlay_Start();                                    // its own thread: waits for d3d11, then hooks Present
    LOGI("[Hotswap] on: key %d, actions from the co-op tick, panel from its own Present hook; log %s\n", Hotswap_Key(), g_log);
}
}  // namespace hs_coop

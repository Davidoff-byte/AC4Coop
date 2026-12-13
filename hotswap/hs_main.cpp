// AC4Hotswap.asi - standalone debug hotswap panel for AC4BFSP.exe 1.08 (loaded by the ASI loader).
// No co-op dependency. Log: plugins\AC4Hotswap.log. Ini: plugins\AC4Hotswap.ini.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include "hs_panel.h"

namespace {
char g_dir[MAX_PATH], g_ini[MAX_PATH], g_log[MAX_PATH];
CRITICAL_SECTION g_logCs;
bool g_logInit = false;

DWORD WINAPI Boot(LPVOID) {
    Hotswap_Init(g_ini);
    Overlay_Start();
    return 0;
}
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

BOOL APIENTRY DllMain(HMODULE m, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(m);
    GetModuleFileNameA(m, g_dir, MAX_PATH);
    if (char* s = strrchr(g_dir, '\\')) s[1] = 0;
    sprintf_s(g_ini, "%sAC4Hotswap.ini", g_dir);
    sprintf_s(g_log, "%sAC4Hotswap.log", g_dir);
    InitializeCriticalSection(&g_logCs);
    g_logInit = true;
    { FILE* f = nullptr; if (fopen_s(&f, g_log, "w") == 0 && f) { fputs("AC4Hotswap loaded\n", f); fclose(f); } }
    // the exe check: only AC4BFSP.exe 1.08 (the addresses are for that build)
    char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, MAX_PATH);
    const char* base = strrchr(exe, '\\'); base = base ? base + 1 : exe;
    if (_stricmp(base, "AC4BFSP.exe") != 0 || *(const unsigned short*)0x400000 != 0x5A4D) { hs::HsFileLog("not AC4BFSP.exe - off"); return TRUE; }
    if (!GetPrivateProfileIntA("Hotswap", "Enabled", 1, g_ini)) { hs::HsFileLog("disabled in ini"); return TRUE; }
    CreateThread(nullptr, 0, Boot, nullptr, 0, nullptr);
    return TRUE;
}

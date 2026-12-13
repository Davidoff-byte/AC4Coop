// AC4Hotswap.asi - standalone debug hotswap panel for AC4BFSP.exe 1.08 (loaded by the ASI loader).
// No co-op dependency. Log: plugins\AC4Hotswap.log. Ini: plugins\AC4Hotswap.ini.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include "hs_panel.h"
#include "hs_game.h"
#include "hs_chars.h"

char g_hsDir[MAX_PATH];   // hs_env_sa.cpp: the plugin folder, no trailing slash

namespace {
char g_dir[MAX_PATH], g_ini[MAX_PATH], g_log[MAX_PATH];
CRITICAL_SECTION g_logCs;
bool g_logInit = false;

// Test bridge (ini [Hotswap] CmdFile=1, off by default): an agent writes one command per line into
// plugins\AC4Hotswap.cmd; it is read, deleted and run through the SAME request queue the panel buttons use.
//   refresh | dump | open | close | add <data-hex|name text> [n] | remove <data-hex|name text> [n] | unlock <data-hex>
// `dump` writes plugins\AC4Hotswap.items.txt (one row per item). Results go to AC4Hotswap.log.
uint32_t FindItem(const hs::Snapshot& s, const char* arg) {
    char* end = nullptr;
    const unsigned long v = strtoul(arg, &end, 16);
    if (end && *end == 0 && v > 0x10000) return (uint32_t)v;
    for (const auto& it : s.items) {   // exact name first, then substring (case-insensitive)
        if (!_stricmp(it.name.c_str(), arg)) return it.data;
    }
    for (const auto& it : s.items) {
        std::string a = it.name, b = arg;
        for (auto& c : a) c = (char)tolower((unsigned char)c);
        for (auto& c : b) c = (char)tolower((unsigned char)c);
        if (!b.empty() && a.find(b) != std::string::npos) return it.data;
    }
    return 0;
}
void RunCmd(char* line) {
    char* nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
    if (!*line) return;
    char verb[32] = {}; int n = 1; char arg[200] = {};
    sscanf_s(line, "%31s", verb, (unsigned)sizeof verb);
    const char* rest = line + strlen(verb); while (*rest == ' ') ++rest;
    strncpy_s(arg, rest, _TRUNCATE);
    // trailing " <n>" = count
    if (char* sp = strrchr(arg, ' ')) { char* e = nullptr; long c = strtol(sp + 1, &e, 10); if (e && *e == 0 && c > 0 && c < 100) { n = (int)c; *sp = 0; } }
    hs::LogLine("[cmd] %s", line);
    const hs::Snapshot s = hs::GetSnapshot();
    if (!_stricmp(verb, "refresh")) hs::Request(hs::Op::Refresh);
    else if (!_stricmp(verb, "rebuild")) hs::Request(hs::Op::Rebuild);
    else if (!_stricmp(verb, "open")) { if (!Hotswap_Shown()) Hotswap_Toggle(); }
    else if (!_stricmp(verb, "close")) { if (Hotswap_Shown()) Hotswap_Toggle(); }
    else if (!_stricmp(verb, "dump")) {
        char p[MAX_PATH]; sprintf_s(p, "%sAC4Hotswap.items.txt", g_dir);
        FILE* f = nullptr;
        if (fopen_s(&f, p, "w") == 0 && f) {
            fprintf(f, "ok=%d version=%u ppm=%08X player=%08X outfit=%d items=%u skipped=%d why=%s\n", s.ok, s.version, s.ppm, s.player,
                    s.currentOutfit, (unsigned)s.items.size(), s.skipped, s.why);
            for (const auto& it : s.items)
                fprintf(f, "%08X\t%s\tcat=%d\tsub=%d\tlocked=%d\tavail=%d\tmodel=%d\tid=%llX\tline=%d\t%s\n", it.data, it.src, it.cat, it.sub, it.locked,
                        it.available, it.hasBuilder, (unsigned long long)it.objId, it.nameId, it.name.c_str());
            fclose(f);
        }
    } else if (!_stricmp(verb, "add") || !_stricmp(verb, "addrebuild") || !_stricmp(verb, "remove") || !_stricmp(verb, "unlock")) {
        const uint32_t d = FindItem(s, arg);
        if (!d) { hs::LogLine("[cmd] no item matches '%s' (snapshot v%u, %u items)", arg, s.version, (unsigned)s.items.size()); return; }
        hs::Request(!_stricmp(verb, "add") ? hs::Op::Add : !_stricmp(verb, "addrebuild") ? hs::Op::AddRebuild : !_stricmp(verb, "remove") ? hs::Op::Remove : hs::Op::UnlockOne, d, n);
    } else hs::LogLine("[cmd] unknown verb '%s'", verb);
}
DWORD WINAPI CmdThread(LPVOID) {
    char p[MAX_PATH]; sprintf_s(p, "%sAC4Hotswap.cmd", g_dir);
    for (;;) {
        Sleep(250);
        FILE* f = nullptr;
        if (fopen_s(&f, p, "r") != 0 || !f) continue;
        char lines[16][256]; int k = 0;
        while (k < 16 && fgets(lines[k], sizeof lines[k], f)) ++k;
        fclose(f);
        DeleteFileA(p);
        for (int i = 0; i < k; ++i) RunCmd(lines[i]);
    }
}

void CharsTick(uint64_t nowUs) { hs_chars::Tick(nowUs); }
char g_devWear[64], g_devRestore[32];

DWORD WINAPI Boot(LPVOID) {
    // Characters tab ([Hotswap] CharacterProbe / CharacterSwap, [Dev] Character* as in the co-op ini)
    hsenv::DevCfg dev;
    dev.controlAt = GetPrivateProfileIntA("Dev", "CharacterControlAt", 0, g_ini);
    dev.wearAt = GetPrivateProfileIntA("Dev", "CharacterWearAt", 0, g_ini);
    GetPrivateProfileStringA("Dev", "CharacterWear", "", g_devWear, sizeof g_devWear, g_ini); dev.wear = g_devWear;
    GetPrivateProfileStringA("Dev", "CharacterRestoreAt", "", g_devRestore, sizeof g_devRestore, g_ini); dev.restoreAt = g_devRestore;
    hs_chars::Init(GetPrivateProfileIntA("Hotswap", "CharacterProbe", 0, g_ini) != 0, GetPrivateProfileIntA("Hotswap", "CharacterSwap", 0, g_ini) != 0, dev);
    Hotswap_SetExtraTab("Characters", &hs_chars::Panel);
    hs::SetTickHook(&CharsTick);
    Hotswap_Init(g_ini);
    Overlay_Start();
    if (GetPrivateProfileIntA("Hotswap", "CmdFile", 0, g_ini)) { hs::LogLine("test bridge on: plugins\\AC4Hotswap.cmd"); CreateThread(nullptr, 0, CmdThread, nullptr, 0, nullptr); }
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
    strncpy_s(g_hsDir, g_dir, _TRUNCATE);
    if (size_t n = strlen(g_hsDir)) if (g_hsDir[n - 1] == '\\') g_hsDir[n - 1] = 0;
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

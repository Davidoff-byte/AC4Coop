// [Net] Transport=eos: the bridge's supervisor. docs/v2/design/eos-core.md; the bridge is v2/eosbridge/main.cpp.
#include <windows.h>
#include <process.h>

#include "eosctl.h"
#include "eosver.h"
#include "../core/log.h"
#include "../core/paths.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace v2::net::eosctl {
namespace {

SRWLOCK     g_lock = SRWLOCK_INIT;   // guards g_p strings, g_code, g_state, g_link, g_joinCode
Params      g_p;
std::string g_name, g_lobby, g_joinCode, g_relay;
char        g_code[16] = {}, g_state[40] = "starting", g_link[12] = "none";
int         g_peers = 0;
bool        g_active = false, g_restart = false;
HANDLE      g_thread = nullptr, g_stopEv = nullptr, g_job = nullptr, g_proc = nullptr;
std::string g_dir, g_exe, g_statusPath, g_manualPath;
FILETIME    g_startFt{};

const char kAlphabet[] = "ACDEFGHJKLMNPQRTUVWXY34679";   // the bridge's MakeCode alphabet

bool FileExists(const std::string& p) { const DWORD a = GetFileAttributesA(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }

std::string Quote(const std::string& s) { return "\"" + s + "\""; }

bool Final(const char* st) {   // a bridge in one of these states stays down: retrying cannot help
    return !strcmp(st, "failed-full") || !strcmp(st, "failed-version") || !strcmp(st, "failed-sameuser") ||
           !strcmp(st, "failed-notarget") || !strcmp(st, "failed-platform");
}

bool Spawn(const std::string& code, const std::string& lobby) {
    std::string cmd = Quote(g_exe);
    char num[32];
    if (g_p.host) {
        _snprintf_s(num, sizeof(num), _TRUNCATE, "%d", g_p.players);
        cmd += " host --name " + Quote(g_name) + " --players " + num;
        _snprintf_s(num, sizeof(num), _TRUNCATE, "%u", (unsigned)g_p.gamePort);
        cmd += std::string(" --game-port ") + num;
        if (g_p.priv) cmd += " --private";
    } else {
        cmd += " join";
        if (!code.empty()) cmd += " --code " + code;
        else cmd += " --lobby " + Quote(lobby);
        _snprintf_s(num, sizeof(num), _TRUNCATE, "%u", (unsigned)g_p.bridgePort);
        cmd += std::string(" --bridge-port ") + num;
        if (g_p.manual) cmd += " --fresh-identity";   // one Windows user is one EOS user (measured 2026-12-08)
    }
    _snprintf_s(num, sizeof(num), _TRUNCATE, "%lu", GetCurrentProcessId());
    cmd += " --ver " AC4COOP_EOS_VER " --relay " + g_relay + " --status " + Quote(g_statusPath) + " --parent " + num +
           " --cache " + (g_p.host ? std::string("host") : std::string("join-") + num);
    if (g_p.redundant >= 1 && g_p.redundant <= 2) cmd += g_p.redundant == 1 ? " --redundant 1" : " --redundant 2";
    if (g_p.jamGuard) cmd += " --jam-guard";
    if (g_p.timerOptOut) cmd += " --timer-optout";
    DeleteFileA(g_statusPath.c_str());

    char logPath[MAX_PATH];
    _snprintf_s(logPath, sizeof(logPath), _TRUNCATE, "%s\\bridge_%lu.log", g_dir.c_str(), GetCurrentProcessId());
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE log = CreateFileA(logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOA si{}; si.cb = sizeof(si);
    if (log != INVALID_HANDLE_VALUE) { si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = log; si.hStdError = log; si.hStdInput = nullptr; }
    PROCESS_INFORMATION pi{};
    std::string mutableCmd = cmd;
    const BOOL ok = CreateProcessA(g_exe.c_str(), &mutableCmd[0], nullptr, nullptr, log != INVALID_HANDLE_VALUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                                   nullptr, g_dir.c_str(), &si, &pi);
    if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    if (!ok) { LOGE("[Eos] bridge did not start (error %lu): %s\n", GetLastError(), g_exe.c_str()); return false; }
    if (g_job) AssignProcessToJobObject(g_job, pi.hProcess);   // the job ends the bridge with the game, whatever happens
    ResumeThread(pi.hThread); CloseHandle(pi.hThread);
    if (g_proc) CloseHandle(g_proc);
    g_proc = pi.hProcess;
    LOGI("[Eos] bridge started (pid %lu): %s %s, log eos\\bridge_%lu.log\n", pi.dwProcessId, g_p.host ? "host" : "join",
         g_p.host ? (g_p.priv ? "private" : "listed") : (code.empty() ? "by lobby id" : code.c_str()), GetCurrentProcessId());
    return true;
}

// state=<s> code=<c> lobby=<id> link=<l> peers=<n> nat=<t> puid=<p>
void ReadStatus() {
    FILE* f = nullptr;
    if (fopen_s(&f, g_statusPath.c_str(), "rb") != 0 || !f) return;
    char line[600] = {};
    fgets(line, sizeof(line), f); fclose(f);
    auto field = [&](const char* key, char* out, size_t n) {
        char pat[24]; _snprintf_s(pat, sizeof(pat), _TRUNCATE, "%s=", key);
        const char* p = strstr(line, pat);
        while (p && p != line && p[-1] != ' ') p = strstr(p + 1, pat);
        if (!p) return;
        p += strlen(pat);
        size_t k = 0; while (p[k] && p[k] != ' ' && p[k] != '\r' && p[k] != '\n' && k + 1 < n) { out[k] = p[k]; ++k; }
        out[k] = 0;
    };
    char st[40] = {}, code[16] = {}, link[12] = {}, peers[8] = {}, lobby[72] = {}, nat[16] = {};
    field("state", st, sizeof(st)); field("code", code, sizeof(code)); field("link", link, sizeof(link));
    field("peers", peers, sizeof(peers)); field("lobby", lobby, sizeof(lobby)); field("nat", nat, sizeof(nat));
    if (!st[0]) return;
    AcquireSRWLockExclusive(&g_lock);
    const bool changed = strcmp(st, g_state) || strcmp(link, g_link) || atoi(peers) != g_peers || (strcmp(code, "-") && strcmp(code, g_code));
    strcpy_s(g_state, st); strcpy_s(g_link, link); g_peers = atoi(peers);
    if (strcmp(code, "-")) strcpy_s(g_code, code);
    ReleaseSRWLockExclusive(&g_lock);
    if (changed) LOGI("[Eos] state=%s link=%s peers=%s code=%s lobby=%s nat=%s\n", st, link, peers, code, lobby, nat);
    if (g_p.host && g_p.manual && strcmp(code, "-")) {   // same PC: hand the code to the joining copy
        static char shared[16] = {};
        if (strcmp(shared, code)) {
            FILE* m = nullptr;
            if (fopen_s(&m, g_manualPath.c_str(), "wb") == 0 && m) { fputs(code, m); fclose(m); strcpy_s(shared, code); LOGI("[Eos] same PC: code %s in eos\\manual_code.txt\n", code); }
        }
    }
}

// Mode=manual joiner: the host copy's code, from a file written after this copy started (minus 60 s: copies boot in parallel)
bool ManualCode(std::string& code) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExA(g_manualPath.c_str(), GetFileExInfoStandard, &a)) return false;
    ULARGE_INTEGER t{}, s{}; t.LowPart = a.ftLastWriteTime.dwLowDateTime; t.HighPart = a.ftLastWriteTime.dwHighDateTime;
    s.LowPart = g_startFt.dwLowDateTime; s.HighPart = g_startFt.dwHighDateTime;
    if (t.QuadPart + 600000000ull < s.QuadPart) return false;   // older than our start - 60 s: a previous run's
    FILE* f = nullptr; char b[16] = {};
    if (fopen_s(&f, g_manualPath.c_str(), "rb") != 0 || !f) return false;
    fgets(b, sizeof(b), f); fclose(f);
    char c[8];
    if (!ValidCode(b, c)) return false;
    code = c;
    return true;
}

unsigned __stdcall Watch(void*) {
    int restarts = 0; ULONGLONG nextSpawn = 0;
    bool waitedLogged = false;
    for (;;) {
        if (WaitForSingleObject(g_stopEv, 500) == WAIT_OBJECT_0) break;
        if (g_proc) ReadStatus();
        AcquireSRWLockExclusive(&g_lock);
        const bool restart = g_restart; g_restart = false;
        std::string code = g_joinCode, lobby = g_lobby;
        char st[40]; strcpy_s(st, g_state);
        ReleaseSRWLockExclusive(&g_lock);
        if (restart && g_proc) {   // F8: a new code
            TerminateProcess(g_proc, 0); WaitForSingleObject(g_proc, 3000); CloseHandle(g_proc); g_proc = nullptr;
            restarts = 0; nextSpawn = 0;
        }
        if (g_proc && WaitForSingleObject(g_proc, 0) == WAIT_OBJECT_0) {
            DWORD rc = 0; GetExitCodeProcess(g_proc, &rc);
            ReadStatus();
            AcquireSRWLockShared(&g_lock); strcpy_s(st, g_state); ReleaseSRWLockShared(&g_lock);
            LOGW("[Eos] bridge exited (code %lu, state %s)\n", rc, st);
            CloseHandle(g_proc); g_proc = nullptr;
            if (Final(st)) { LOGE("[Eos] not restarted: %s\n", st); continue; }
            nextSpawn = GetTickCount64() + 5000;
        }
        if (!g_proc && !Final(st)) {
            if (!g_p.host && code.empty() && lobby.empty()) {
                if (g_p.manual && ManualCode(code)) { LOGI("[Eos] same PC: the host's code %s\n", code.c_str()); AcquireSRWLockExclusive(&g_lock); g_joinCode = code; ReleaseSRWLockExclusive(&g_lock); }
                else { if (!waitedLogged) { LOGI("[Eos] join: no lobby or code yet (%s)\n", g_p.manual ? "waiting for the host copy's eos\\manual_code.txt" : "pick one in the launcher, or copy the host's code and press F8"); waitedLogged = true; } continue; }
            }
            if (GetTickCount64() < nextSpawn) continue;
            if (restarts >= 5) { if (restarts == 5) { LOGE("[Eos] bridge died 5 times - not restarted\n"); ++restarts; } continue; }
            if (Spawn(code, lobby)) ++restarts; else nextSpawn = GetTickCount64() + 30000;
        }
    }
    if (g_proc) {   // the bridge leaves / destroys its lobby when its parent goes; ending it here is the fast path
        TerminateProcess(g_proc, 0); CloseHandle(g_proc); g_proc = nullptr;
    }
    return 0;
}

}  // namespace

bool ValidCode(const char* text, char out[8]) {
    int n = 0;
    for (const char* p = text; p && *p; ++p) {
        if (*p == ' ' || *p == '-' || *p == '\t' || *p == '\r' || *p == '\n') continue;
        const char c = (char)toupper((unsigned char)*p);
        if (!strchr(kAlphabet, c) || n >= 6) return false;
        out[n++] = c;
    }
    out[n] = 0;
    return n == 6;
}

bool Available() {
    const std::string dir = std::string(Paths::ModuleDir()) + "\\eos";
    return FileExists(dir + "\\eos_bridge.exe") && FileExists(dir + "\\eos.ini");
}

bool Start(const Params& p) {
    if (g_active) return true;
    g_p = p;
    g_name = p.name ? p.name : ""; g_lobby = p.lobby ? p.lobby : ""; g_relay = p.relay && *p.relay ? p.relay : "allow";
    for (char& c : g_name) if (c == '"') c = '\'';
    for (char& c : g_lobby) if (c == '"' || c == ' ') c = '_';
    if (g_relay != "allow" && g_relay != "force" && g_relay != "none") g_relay = "allow";
    char code[8] = {};
    if (p.code && *p.code) { if (ValidCode(p.code, code)) g_joinCode = code; else LOGE("[Eos] JoinCode \"%.20s\" is not a 6-character EOS code\n", p.code); }
    g_dir = std::string(Paths::ModuleDir()) + "\\eos";
    g_exe = g_dir + "\\eos_bridge.exe";
    char sp[64]; _snprintf_s(sp, sizeof(sp), _TRUNCATE, "\\status_%lu.txt", GetCurrentProcessId());
    g_statusPath = g_dir + sp;
    g_manualPath = g_dir + "\\manual_code.txt";
    if (!FileExists(g_exe) || !FileExists(g_dir + "\\eos.ini")) {
        LOGE("[Eos] %s or eos\\eos.ini missing - Transport=eos needs the eos folder from the package; co-op link off\n", g_exe.c_str());
        return false;
    }
    FILETIME c, e, k, u; GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u); g_startFt = c;
    if (p.host && p.manual) DeleteFileA(g_manualPath.c_str());   // a fresh code for this run's joiner
    g_job = CreateJobObjectW(nullptr, nullptr);
    if (g_job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{}; li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &li, sizeof(li));
    }
    g_stopEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = (HANDLE)_beginthreadex(nullptr, 0, Watch, nullptr, 0, nullptr);
    g_active = g_thread != nullptr;
    LOGI("[Eos] transport eos (%s): %s, relay %s, redundant %d, jam guard %d, timer opt-out %d, ver %s%s\n", p.host ? "host" : "join",
         p.host ? (p.priv ? "private lobby" : "listed lobby") : (!g_joinCode.empty() ? "by code" : !g_lobby.empty() ? "by lobby id" : "no target yet"),
         g_relay.c_str(), p.redundant, p.jamGuard ? 1 : 0, p.timerOptOut ? 1 : 0, AC4COOP_EOS_VER, p.manual ? ", same PC (manual)" : "");
    return g_active;
}

void Stop() {
    if (!g_active) return;
    SetEvent(g_stopEv);
    WaitForSingleObject(g_thread, 4000);
    g_active = false;
    if (g_job) { CloseHandle(g_job); g_job = nullptr; }
}

bool Active() { return g_active; }

bool Code(char out[16]) {
    AcquireSRWLockShared(&g_lock);
    const bool have = g_code[0] != 0;
    if (have) strcpy_s(out, 16, g_code);
    ReleaseSRWLockShared(&g_lock);
    return have;
}

void StatusText(char* out, size_t n) {
    AcquireSRWLockShared(&g_lock);
    if (!strcmp(g_state, "connected")) _snprintf_s(out, n, _TRUNCATE, "EOS %s", g_link);
    else _snprintf_s(out, n, _TRUNCATE, "EOS %s", g_state);
    ReleaseSRWLockShared(&g_lock);
}

bool JoinCode(const char* code) {
    char c[8];
    if (!g_active || g_p.host || !ValidCode(code, c)) return false;
    AcquireSRWLockExclusive(&g_lock);
    g_joinCode = c; g_lobby.clear(); g_restart = true; strcpy_s(g_state, "starting");
    ReleaseSRWLockExclusive(&g_lock);
    LOGI("[Eos] F8: joining code %s\n", c);
    return true;
}

}  // namespace v2::net::eosctl

// Lobby UI poll thread. See lobby_ui.h.
//   host: the code goes into the window title and onto the clipboard whenever it changes (the LAN code first, then the
//         internet code); F7 copies it again.
//   join: F8 reads a code from the clipboard and joins that host (net::JoinByCode); the title says joining / connected.
// Keys act only while a window of this process has focus (GetAsyncKeyState is system-wide: F8 in a chat window must not
// start a join).
#include <windows.h>
#include <process.h>

#include "lobby_ui.h"
#include "lobby.h"
#include "eosctl.h"
#include "net.h"
#include "../core/log.h"

#include <cstdio>
#include <cstring>

namespace v2::net::lobbyui {
namespace {

constexpr char kTag[] = " | AC4Coop ";   // what we append to the game's title

HANDLE g_thread = nullptr;
HANDLE g_stopEv = nullptr;
bool   g_host = false;

bool GameHasFocus() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

bool CopyToClipboard(HWND owner, const char* text) {
    if (!OpenClipboard(owner)) return false;
    bool ok = false;
    if (EmptyClipboard()) {
        const size_t n = strlen(text) + 1;
        if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n)) {
            if (void* p = GlobalLock(g)) { memcpy(p, text, n); GlobalUnlock(g); ok = SetClipboardData(CF_TEXT, g) != nullptr; }
            if (!ok) GlobalFree(g);   // on success the clipboard owns it
        }
    }
    CloseClipboard();
    return ok;
}

bool ReadClipboard(HWND owner, char* out, size_t n) {
    out[0] = 0;
    if (!OpenClipboard(owner)) return false;
    if (HANDLE h = GetClipboardData(CF_TEXT)) {   // CF_UNICODETEXT is converted by the system
        if (const char* p = (const char*)GlobalLock(h)) { strncpy_s(out, n, p, _TRUNCATE); GlobalUnlock(h); }
    }
    CloseClipboard();
    char* s = out;   // trim the spaces and newlines chat apps add around a pasted code
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
    if (s != out) memmove(out, s, strlen(s) + 1);
    for (size_t L = strlen(out); L && strchr(" \t\r\n", out[L - 1]); --L) out[L - 1] = 0;
    return out[0] != 0;
}

void Status(char* out, size_t n) {
    if (g_host) {
        char code[16];
        const bool have = lobby::HostCode(code);
        const int guests = net::LivePeers();
        char who[32];
        if (!guests) strcpy_s(who, "waiting for a guest");
        else _snprintf_s(who, sizeof(who), _TRUNCATE, "%d guest%s joined", guests, guests == 1 ? "" : "s");
        if (eosctl::Active()) {
            char eos[40]; eosctl::StatusText(eos, sizeof(eos));
            _snprintf_s(out, n, _TRUNCATE, "host code %s (F7 copies) | %s | %s", have ? code : "...", who, eos);
        } else _snprintf_s(out, n, _TRUNCATE, "host code %s (F7 copies) | %s", have ? code : "...", who);
        return;
    }
    char target[32];
    net::JoinTargetText(target, sizeof(target));
    const bool joined = net::SelfId() != kNoPeer;
    const char* st = joined ? (net::PeerLive(0) ? "connected" : "host silent")
                            : target[0] ? "joining... (F8 joins the code on the clipboard)" : "copy the host's code, press F8";
    if (eosctl::Active()) {
        char eos[40]; eosctl::StatusText(eos, sizeof(eos));
        if (target[0]) _snprintf_s(out, n, _TRUNCATE, "join %s | %s | %s", target, st, eos);
        else _snprintf_s(out, n, _TRUNCATE, "%s | %s", st, eos);
    } else if (target[0]) _snprintf_s(out, n, _TRUNCATE, "join %s | %s", target, st);
    else _snprintf_s(out, n, _TRUNCATE, "%s", st);
}

// The window's own title, without what we appended (a title read after we set it still carries our tag).
void BaseTitle(HWND w, char* out, size_t n) {
    out[0] = 0;
    DWORD_PTR r = 0;
    if (!SendMessageTimeoutA(w, WM_GETTEXT, (WPARAM)n, (LPARAM)out, SMTO_NORMAL | SMTO_ABORTIFHUNG, 200, &r)) out[0] = 0;
    out[n - 1] = 0;
    if (char* tag = strstr(out, kTag)) *tag = 0;
}

bool SetTitle(HWND w, const char* t) {
    DWORD_PTR r = 0;
    return SendMessageTimeoutA(w, WM_SETTEXT, 0, (LPARAM)t, SMTO_NORMAL | SMTO_ABORTIFHUNG, 200, &r) != 0 && r != 0;
}

unsigned __stdcall UiThread(void*) {
    // The clipboard owner: our own message-only window, pumped below, so the clipboard never talks to the game's window.
    HWND clip = CreateWindowExA(0, "STATIC", "AC4Coop lobby", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    HWND wnd = nullptr;
    char base[256] = {}, last[512] = {}, copied[16] = {}, m[256];
    bool f7prev = false, f8prev = false;
    ULONGLONG lastTitle = 0;
    for (;;) {
        if (MsgWaitForMultipleObjects(1, &g_stopEv, FALSE, 50, QS_ALLINPUT) == WAIT_OBJECT_0) break;
        MSG msg; while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        if (wnd && !IsWindow(wnd)) wnd = nullptr;
        if (!wnd && (wnd = (HWND)lobby::FindGameWindow()) != nullptr) {
            BaseTitle(wnd, base, sizeof(base)); last[0] = 0;
            LOGI("[Lobby] UI: game window %p \"%s\"\n", (void*)wnd, base);
        }

        // Host: copy the code whenever it changes (the LAN code first, the internet code once the host thread has it).
        char code[16];
        if (g_host && lobby::HostCode(code) && strcmp(code, copied) != 0) {
            const bool ok = CopyToClipboard(clip, code);
            LOGI("[Lobby] host code %s %s\n", code, ok ? "copied to the clipboard" : "NOT copied (clipboard busy; F7 copies it)");
            strcpy_s(copied, code);   // once per code either way: F7 is the retry
        }

        // Keys: edge-triggered, only while this process has focus.
        const bool focus = GameHasFocus();
        const bool f7 = focus && (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
        const bool f8 = focus && (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
        if (f7 && !f7prev) {
            if (!g_host) LOGI("[Lobby] F7: only the host has a code to copy (F8 joins the code on the clipboard)\n");
            else if (!lobby::HostCode(code)) LOGI("[Lobby] F7: no host code yet\n");
            else LOGI("[Lobby] F7: host code %s %s\n", code, CopyToClipboard(clip, code) ? "copied" : "NOT copied (clipboard busy)");
        }
        if (f8 && !f8prev) {
            char text[128], err[192];
            if (g_host) LOGI("[Lobby] F8 ignored: this copy hosts ([Net] Mode=host)\n");
            else if (!ReadClipboard(clip, text, sizeof(text))) LOGI("[Lobby] F8: the clipboard holds no text\n");
            else if (!net::JoinByCode(text, err, sizeof(err))) LOGW("[Lobby] F8: not joined - %s\n", err);
            // success is logged by net::JoinByCode
        }
        f7prev = f7; f8prev = f8;

        // Title: at most once a second, and only when the text changes.
        const ULONGLONG now = GetTickCount64();
        if (wnd && now - lastTitle >= 1000) {
            lastTitle = now;
            char st[160];
            Status(st, sizeof(st));
            _snprintf_s(m, sizeof(m), _TRUNCATE, "%s%s%s", base[0] ? base : "AC4", kTag, st);
            if (strcmp(m, last) != 0) {
                if (!SetTitle(wnd, m)) LOGD("[Lobby] UI: title not set (error %lu); retried in 1 s\n", GetLastError());
                else strcpy_s(last, m);
            }
        }
    }
    if (wnd && IsWindow(wnd) && base[0]) SetTitle(wnd, base);
    if (clip) DestroyWindow(clip);
    return 0;
}

}  // namespace

void Start(bool host) {
    if (g_thread) return;
    g_host = host;
    g_stopEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = (HANDLE)_beginthreadex(nullptr, 0, UiThread, nullptr, 0, nullptr);
    if (!g_thread) LOGE("[Lobby] UI thread not started - no title, clipboard or F7/F8\n");
    else LOGI("[Lobby] UI: the code in the window title%s; %s\n", host ? " and on the clipboard" : "",
              host ? "F7 copies the code again" : "F8 joins the code on the clipboard");
}

void Stop() {
    if (!g_thread) return;
    SetEvent(g_stopEv);
    WaitForSingleObject(g_thread, 500);
}

}  // namespace v2::net::lobbyui

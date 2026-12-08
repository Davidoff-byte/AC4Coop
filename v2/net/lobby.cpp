// Lobby host thread. See lobby.h. Order (v1 c9a8e07):
//   1. the LAN and same-PC codes (the LAN code is the code to share until an internet code exists);
//   2. UPnP: remove a stale "AC4Coop" mapping of this PC, map UDP LocalPort (next ports on a 718 conflict, lease 7200 s),
//      read the router's external address;
//   3. STUN: one Binding request through the game socket (3 tries, 1 s each) -> the address the internet sees;
//   4. the verdict (lobbycode::PickHostCode) and the internet code, with advice for the player;
//   5. keep alive: a STUN request every 25 s while no guest is joined (keeps an outer NAT mapping open, logs a changed
//      public mapping and the new code), the UPnP lease renewed every 30 min;
//   6. removal: when the game window goes away (the game is closing; re-added if a window comes back) and on Stop.
//      v2 has no exit hook outside the loader lock, where WinHTTP must not run; a crash leaves the mapping to its lease
//      and to step 2 of the next host start.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <process.h>

#include "lobby.h"
#include "lobbycode.h"
#include "eosctl.h"
#include "net.h"
#include "upnp.h"
#include "../core/config.h"
#include "../core/log.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#pragma comment(lib, "bcrypt.lib")

namespace v2::net::lobby {
namespace {

constexpr uint32_t   kLeaseSec   = 7200;      // v1: the router forgets it 2 h after a crash
constexpr ULONGLONG  kStunKeepMs = 25000;     // v1: under the common 30 s UDP NAT timeout
constexpr ULONGLONG  kRenewMs    = 1800000;   // v1: 30 min = a quarter of the lease
constexpr DWORD      kPollMs     = 250;
const char           kDesc[]     = "AC4Coop"; // v1's description too, so a stale v1 mapping is removed as well

HANDLE   g_thread = nullptr;
HANDLE   g_stopEv = nullptr;
uint16_t g_port = 0;
SRWLOCK  g_codeLock = SRWLOCK_INIT;
char     g_code[lobbycode::kTextBytes] = {};

// [Net] VpnCode (2026-12-07, the owner: "fix the issue with my game copying the wrong code"): the first VPN-like
// adapter's code (Radmin, ZeroTier, Hamachi, ...), shared instead of the LAN code when no internet code is good.
char     g_vpnCode[lobbycode::kTextBytes] = {};
char     g_vpnName[64] = {};

void SetCode(const char* code) {
    AcquireSRWLockExclusive(&g_codeLock);
    strncpy_s(g_code, code, _TRUNCATE);
    ReleaseSRWLockExclusive(&g_codeLock);
}

bool Stopping(DWORD waitMs = 0) { return WaitForSingleObject(g_stopEv, waitMs) == WAIT_OBJECT_0; }

const char* Ip(uint32_t ip, char* b, size_t n) {
    _snprintf_s(b, n, _TRUNCATE, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
    return b;
}

// "host:port" (port 3478 if none) -> IPv4, host order. Blocking DNS: this thread only.
bool ResolveServer(const char* hostPort, uint32_t* ip, uint16_t* port) {
    char host[128]; strncpy_s(host, hostPort, _TRUNCATE);
    unsigned p = 3478;
    if (char* colon = strrchr(host, ':')) { *colon = 0; p = (unsigned)atoi(colon + 1); }
    if (!host[0] || p == 0 || p > 65535) return false;
    addrinfo hints{}; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(host, nullptr, &hints, &res) != 0 || !res) return false;
    *ip = ntohl(((sockaddr_in*)res->ai_addr)->sin_addr.S_un.S_addr);
    *port = (uint16_t)p;
    freeaddrinfo(res);
    return true;
}

// One Binding request through the game socket (the net thread sends it and routes the answer). True when the answer
// arrived within waitMs.
bool StunOnce(uint32_t srvIp, uint16_t srvPort, DWORD waitMs, uint32_t* ip, uint16_t* port) {
    uint8_t tid[12];
    if (!BCRYPT_SUCCESS(BCryptGenRandom(nullptr, tid, sizeof(tid), BCRYPT_USE_SYSTEM_PREFERRED_RNG))) {
        LARGE_INTEGER q; QueryPerformanceCounter(&q);
        uint32_t seed = q.LowPart ^ (GetCurrentProcessId() << 8) ^ (uint32_t)GetTickCount64();
        for (uint8_t& b : tid) { seed = seed * 1103515245u + 12345u; b = (uint8_t)(seed >> 16); }
    }
    if (!net::StunPost(srvIp, srvPort, tid)) return false;
    const ULONGLONG t0 = GetTickCount64();
    while (GetTickCount64() - t0 < waitMs) {
        if (net::StunAnswer(ip, port)) return true;
        if (Stopping(20)) break;
    }
    net::StunCancel();
    return false;
}

// Log the verdict and the internet code; it becomes the code to share.
void Announce(const lobbycode::HostFacts& f) {
    const lobbycode::HostChoice h = lobbycode::PickHostCode(f);
    char a[20];
    const bool good = h.ip && (h.verdict == lobbycode::Verdict::kOk || h.verdict == lobbycode::Verdict::kPublic);
    // [Net] VpnCode: no good internet code, a VPN adapter up -> its code goes to the title, clipboard and F7. Two-machine
    // run 1 and its retry: NO_STUN, the clipboard held the LAN code 192.168.0.139, the guest on Radmin hung on "joining".
    const bool vpn = !good && Cfg().vpnCode && g_vpnCode[0];
    if (vpn) {
        SetCode(g_vpnCode);
        LOGW("[Lobby] host code to share %s (adapter %s): no internet code works (verdict=%s); a guest on the same %s "
             "network joins with it\n", g_vpnCode, g_vpnName, lobbycode::VerdictName(h.verdict), g_vpnName);
    }
    if (!h.ip) {
        LOGW("[Lobby] host verdict=%s - %s\n", lobbycode::VerdictName(h.verdict), lobbycode::VerdictAdvice(h.verdict));
        return;
    }
    char code[lobbycode::kTextBytes];
    lobbycode::Encode(h.ip, h.port, code);
    if (!vpn) SetCode(code);
    ::v2::log::Write(good ? ::v2::log::kInfo : ::v2::log::kWarn, "[Lobby] host internet code %s (%s:%u) verdict=%s - %s\n", code,
               Ip(h.ip, a, sizeof(a)), h.port, lobbycode::VerdictName(h.verdict), lobbycode::VerdictAdvice(h.verdict));
}

// Mappings this PC left behind (a crash, a quit before removal) on the ports a host start may use.
void RemoveStale(const upnp::Gateway& gw, uint32_t lan, uint16_t port) {
    char err[256];
    for (int k = 0; k < 10 && !Stopping(); ++k) {
        uint32_t client = 0; uint16_t intPort = 0; char desc[64] = {};
        const uint16_t p = (uint16_t)(port + k);
        if (upnp::GetUdpMapping(gw, p, &client, &intPort, desc, sizeof(desc), err, sizeof(err)) && client == lan &&
            strcmp(desc, kDesc) == 0) {
            const bool del = upnp::DeleteUdpMapping(gw, p, err, sizeof(err));
            LOGI("[Lobby] UPnP removed a stale %s mapping UDP %u: %s\n", kDesc, p, del ? "ok" : err);
        }
    }
}

bool Unmap(const upnp::Gateway& gw, uint16_t extPort, const char* why) {
    char err[256];
    const bool ok = upnp::DeleteUdpMapping(gw, extPort, err, sizeof(err));
    if (ok) LOGI("[Lobby] UPnP mapping UDP %u removed (%s)\n", extPort, why);
    else LOGW("[Lobby] UPnP mapping UDP %u not removed (%s): %s - it expires with its lease\n", extPort, why, err);
    return ok;
}

// The game window: this process's largest visible unowned top-level window (no engine handle is used).
struct FindCtx { DWORD pid; HWND best; LONG area; };
BOOL CALLBACK FindProc(HWND h, LPARAM lp) {
    FindCtx* c = (FindCtx*)lp;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid != c->pid || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    RECT r; if (!GetWindowRect(h, &r)) return TRUE;
    const LONG a = (r.right - r.left) * (r.bottom - r.top);
    if (a > c->area) { c->area = a; c->best = h; }
    return TRUE;
}
HWND GameWindow() { return (HWND)FindGameWindow(); }

unsigned __stdcall HostThread(void*) {
    const Config& c = Cfg();
    const uint16_t port = g_port;
    char a[20], b[20], err[256], name[128] = {}, code[lobbycode::kTextBytes];
    lobbycode::HostFacts f; f.localPort = port;

    // ---- 1. LAN and same-PC codes ----
    f.haveLan = upnp::PrimaryIPv4(&f.lanIp, name, sizeof(name)) || upnp::DefaultRouteIPv4(&f.lanIp);
    if (f.haveLan) {
        lobbycode::Encode(f.lanIp, port, code);
        SetCode(code);
        LOGI("[Lobby] host LAN code %s (%s:%u%s%s) - same network only\n", code, Ip(f.lanIp, a, sizeof(a)), port,
             name[0] ? ", adapter " : "", name);
    } else {
        LOGW("[Lobby] host LAN address not found (no IPv4 route) - no LAN code\n");
    }
    {   // every other adapter's code (a VPN LAN such as Radmin, ZeroTier, Hamachi; a second network card): log only
        uint32_t ips[8]; char names[8][64];
        const int n = upnp::OtherIPv4(f.haveLan ? f.lanIp : 0, ips, names, 8);
        char vpnNames[256] = {};
        upnp::VpnLikeAdapters(vpnNames, sizeof(vpnNames));
        for (int i = 0; i < n; ++i) {
            lobbycode::Encode(ips[i], port, code);
            LOGI("[Lobby] host code %s (%s:%u, adapter %s) - a guest on that adapter's network\n", code,
                 Ip(ips[i], a, sizeof(a)), port, names[i]);
            if (!g_vpnCode[0] && names[i][0] && strstr(vpnNames, names[i])) {   // the first VPN-like one ([Net] VpnCode)
                strncpy_s(g_vpnCode, code, _TRUNCATE); strncpy_s(g_vpnName, names[i], _TRUNCATE);
            }
        }
    }
    lobbycode::Encode(0x7F000001u, port, code);
    LOGI("[Lobby] host same-PC code %s (127.0.0.1:%u)\n", code, port);
    char vpn[256];
    if (upnp::VpnLikeAdapters(vpn, sizeof(vpn))) {
        // Harness 2026-12-01 on the owner's PC: the routing table's best adapter was ProtonVPN (10.2.0.2), so the LAN
        // code named the VPN address.
        if (name[0] && strstr(vpn, name))
            LOGW("[Lobby] the LAN code names a VPN adapter (%s): only a guest on that VPN can use it, and UPnP and STUN go "
                 "through the VPN too (VPN-like adapters up: %s)\n", name, vpn);
        else LOGI("[Lobby] VPN-like adapter(s) up: %s; the codes use %s\n", vpn, name[0] ? name : "the default route");
    }

    // ---- 2. UPnP ----
    upnp::Gateway gw{};
    uint32_t lease = 0;
    if (!c.upnp) LOGI("[Lobby] UPnP off ([Net] Upnp=0)\n");
    else if (!f.haveLan) LOGW("[Lobby] UPnP skipped: no LAN address\n");
    else if (!upnp::Discover(f.lanIp, &gw, err, sizeof(err))) LOGW("[Lobby] UPnP: %s\n", err);
    else {
        LOGI("[Lobby] UPnP gateway %s (%s)\n", gw.location, gw.service);
        RemoveStale(gw, f.lanIp, port);
        int ue = 0;
        if (!Stopping()) f.mapped = upnp::AddUdpMappingAny(gw, port, kLeaseSec, kDesc, &f.extPort, &ue, &lease, err, sizeof(err));
        if (f.mapped) LOGI("[Lobby] UPnP mapped UDP %u -> this PC:%u (lease %u s%s)\n", f.extPort, port, lease,
                           f.extPort != port ? ", port conflict skipped" : "");
        else LOGW("[Lobby] UPnP mapping refused: %s\n", err);
        f.haveExt = !Stopping() && upnp::GetExternalIp(gw, &f.extIp, err, sizeof(err));
        if (f.haveExt) LOGI("[Lobby] UPnP external address %s (%s)\n", Ip(f.extIp, a, sizeof(a)),
                            lobbycode::AddressClass(f.extIp) == 0 ? "public" : "not public");
        else LOGW("[Lobby] UPnP external address unknown: %s\n", err);
    }

    // ---- 3. STUN ----
    uint32_t srvIp = 0; uint16_t srvPort = 0;
    bool haveSrv = false;
    if (!c.stunServer[0]) LOGI("[Lobby] STUN off ([Net] StunServer= empty)\n");
    else if (!(haveSrv = ResolveServer(c.stunServer, &srvIp, &srvPort))) LOGW("[Lobby] STUN server %s did not resolve\n", c.stunServer);
    else {
        for (int i = 0; i < 3 && !f.stun && !Stopping(); ++i) f.stun = StunOnce(srvIp, srvPort, 1000, &f.stunIp, &f.stunPort);
        if (f.stun) LOGI("[Lobby] STUN: the internet sees this game socket as %s:%u (server %s = %s:%u)\n",
                         Ip(f.stunIp, a, sizeof(a)), f.stunPort, c.stunServer, Ip(srvIp, b, sizeof(b)), srvPort);
        else LOGW("[Lobby] STUN: no answer from %s in 3 tries\n", c.stunServer);
    }

    // ---- 4. verdict and code ----
    if (!Stopping()) Announce(f);

    // ---- 5. keep alive, 6. removal ----
    ULONGLONG lastStun = GetTickCount64(), lastMap = GetTickCount64();
    HWND wnd = nullptr;
    bool exitUnmapped = false;
    while (!Stopping(kPollMs)) {
        const ULONGLONG now = GetTickCount64();
        if (haveSrv && net::LivePeers() == 0 && now - lastStun >= kStunKeepMs) {
            lastStun = now;
            uint32_t ip = 0; uint16_t p = 0;
            if (StunOnce(srvIp, srvPort, 1000, &ip, &p) && (!f.stun || ip != f.stunIp || p != f.stunPort)) {
                if (f.stun) LOGW("[Lobby] STUN: public mapping changed %s:%u -> %s:%u (the old code no longer works)\n",
                                 Ip(f.stunIp, a, sizeof(a)), f.stunPort, Ip(ip, b, sizeof(b)), p);
                f.stun = true; f.stunIp = ip; f.stunPort = p;
                Announce(f);
            }
        }
        if (f.mapped && lease && now - lastMap >= kRenewMs) {
            lastMap = now;
            int ue = 0; uint32_t l2 = 0;
            if (upnp::AddUdpMapping(gw, f.extPort, port, kLeaseSec, kDesc, &ue, &l2, err, sizeof(err)))
                LOGI("[Lobby] UPnP lease renewed: UDP %u for %u s\n", f.extPort, l2);
            else LOGW("[Lobby] UPnP lease renewal failed: %s\n", err);
        }
        // The game window: once seen, its disappearance with no other window of ours is the game closing.
        const bool lost = wnd && !IsWindow(wnd);
        if (lost || !wnd) wnd = GameWindow();
        if (lost && !wnd && f.mapped) { Unmap(gw, f.extPort, "the game window closed"); f.mapped = false; exitUnmapped = true; }
        if (wnd && exitUnmapped) {   // a window again: the game did not exit after all
            int ue = 0;
            exitUnmapped = false;
            f.mapped = upnp::AddUdpMapping(gw, f.extPort, port, kLeaseSec, kDesc, &ue, &lease, err, sizeof(err));
            if (f.mapped) LOGI("[Lobby] game window back: UPnP mapping UDP %u restored\n", f.extPort);
            else LOGW("[Lobby] game window back: UPnP mapping UDP %u not restored: %s\n", f.extPort, err);
            lastMap = now;
        }
    }
    if (f.mapped) Unmap(gw, f.extPort, "stop");
    return 0;
}

}  // namespace

void StartHost(uint16_t localPort) {
    if (g_thread) return;
    g_port = localPort;
    g_stopEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = (HANDLE)_beginthreadex(nullptr, 0, HostThread, nullptr, 0, nullptr);
    if (!g_thread) LOGE("[Lobby] host thread not started - no codes, no UPnP/STUN\n");
}

void Stop() {
    if (!g_thread) return;
    SetEvent(g_stopEv);
    if (WaitForSingleObject(g_thread, 3000) != WAIT_OBJECT_0) LOGW("[Lobby] host thread still busy after 3 s at stop\n");
}

bool HostCode(char out[16]) {
    if (eosctl::Active()) return eosctl::Code(out);   // Transport=eos: the lobby's 6-character code
    AcquireSRWLockShared(&g_codeLock);
    strncpy_s(out, 16, g_code, _TRUNCATE);
    ReleaseSRWLockShared(&g_codeLock);
    return out[0] != 0;
}

void* FindGameWindow() {
    FindCtx c{ GetCurrentProcessId(), nullptr, 0 };
    EnumWindows(FindProc, (LPARAM)&c);
    return c.best;
}

}  // namespace v2::net::lobby

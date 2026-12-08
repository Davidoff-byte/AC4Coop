// eos_bridge (v2) - the co-op connection: EOS lobbies (the server browser) and EOS P2P with Epic's relay as the fallback.
// docs/v2/design/eos-core.md. x64 (the EOS SDK ships no Win32 DLL); the x86 game talks to it over loopback UDP and keeps
// its protocol-v2 session unchanged.
//
//   eos_bridge host --name <s> [--players 2] [--private] [--game-port 47801]
//   eos_bridge join (--lobby <id> | --code <C>) [--bridge-port 47900]
//   eos_bridge list --out <file>                     one shot: L<TAB>id<TAB>name<TAB>members<TAB>max<TAB>code<TAB>ver, then N<TAB>count
//   common: [--ver v] [--relay allow|force|none] [--ini <eos.ini>] [--cache <tag>] [--status <file>] [--parent <pid>]
//           [--fresh-identity] (tests: a second copy on one PC) [--echo] (tests: send P2P data back, no game)
//
// Host data path: one loopback socket per remote player (127.0.0.1:ephemeral -> 127.0.0.1:<game-port>), so the host's
// session sees every guest at its own address, as over UDP. Guest: one socket on 127.0.0.1:<bridge-port>; the remote
// is the lobby owner. Datagrams over EOS_P2P_MAX_PACKET_SIZE (1170 B) are dropped and counted (tooBig), never split.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
#include "eos_core.h"
#include "../net/eosver.h"

static const uint8_t kDataChannel = 1, kCtlChannel = 2;
static const int     kMaxSlots = 7;

struct Stats { uint64_t udpIn, udpOut, p2pIn, p2pOut, tooBig, sendFail, refused, foreign; } g_st = {};
// Per 5 s stats line: the longest pump-loop period and the longest gap between P2P data packets received. A link drop
// with loopMaxMs small and rxGapMaxMs >= 500 on both bridges is the path (the relay), not a bridge stall (E2 run 4).
static double g_loopMaxMs = 0, g_rxGapMaxMs = 0, g_lastP2pInMs = 0;
static void NoteP2pIn()
{
    const double now = NowMs();
    if (g_lastP2pInMs > 0 && now - g_lastP2pInMs > g_rxGapMaxMs) g_rxGapMaxMs = now - g_lastP2pInMs;
    g_lastP2pInMs = now;
}
static bool g_echo = false;
static volatile bool g_quit = false;
static BOOL WINAPI OnCtrl(DWORD) { g_quit = true; return TRUE; }

// ---- status file: one line, rewritten (temp + rename) on change; the ASI and the launcher read it ------------------
static std::string g_statusPath, g_state = "starting", g_code = "-", g_nat = "-", g_link = "none";
static int g_peers = 0;
static void WriteStatus(bool force = false)
{
    if (g_statusPath.empty()) return;
    char line[600];
    _snprintf_s(line, sizeof(line), _TRUNCATE, "state=%s code=%s lobby=%s link=%s peers=%d nat=%s puid=%s\n", g_state.c_str(), g_code.c_str(),
                g_lobbyId.empty() ? "-" : g_lobbyId.c_str(), g_link.c_str(), g_peers, g_nat.c_str(), Puid(g_me).c_str());
    static std::string last;
    if (!force && last == line) return;
    last = line;
    const std::string tmp = g_statusPath + ".tmp";
    FILE* f = nullptr;
    if (fopen_s(&f, tmp.c_str(), "wb") == 0 && f) { fputs(line, f); fclose(f); MoveFileExA(tmp.c_str(), g_statusPath.c_str(), MOVEFILE_REPLACE_EXISTING); }
}
static void SetState(const char* s) { if (g_state != s) printf("state: %s\n", s); g_state = s; WriteStatus(); }

static SOCKET OpenLoopback(int port)   // 0 = ephemeral
{
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return s;
    sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons((u_short)port); inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (bind(s, (sockaddr*)&a, sizeof(a))) { printf("bind 127.0.0.1:%d failed (%d)\n", port, WSAGetLastError()); closesocket(s); return INVALID_SOCKET; }
    u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
    int big = 1 << 20; setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char*)&big, sizeof(big)); setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char*)&big, sizeof(big));
    return s;
}
static uint16_t PortOf(SOCKET s) { sockaddr_in a = {}; int n = sizeof(a); getsockname(s, (sockaddr*)&a, &n); return ntohs(a.sin_port); }

// ---- host: one slot per remote player -----------------------------------------------------------------------------
struct Slot { bool used; EOS_ProductUserId puid; std::string id; SOCKET s; double lastRxMs; EOS_ENetworkConnectionType link; };
static Slot g_slot[kMaxSlots] = {};
static int g_players = 2;
static sockaddr_in g_gameAddr = {};   // host: 127.0.0.1:<game-port>; guest: the last local sender
static int UsedSlots() { int n = 0; for (const Slot& s : g_slot) n += s.used; return n; }
static Slot* FindSlot(EOS_ProductUserId p) { const std::string id = Puid(p); for (Slot& s : g_slot) if (s.used && s.id == id) return &s; return nullptr; }
static Slot* OpenSlot(EOS_ProductUserId p)
{
    if (Slot* s = FindSlot(p)) return s;
    if (UsedSlots() >= g_players - 1) return nullptr;
    for (Slot& s : g_slot) if (!s.used) {
        s.s = OpenLoopback(0);
        if (s.s == INVALID_SOCKET) return nullptr;
        s.used = true; s.puid = p; s.id = Puid(p); s.lastRxMs = NowMs(); s.link = EOS_ENetworkConnectionType::EOS_NCT_NoConnection;
        printf("peer %s -> slot on 127.0.0.1:%u\n", s.id.c_str(), PortOf(s.s));
        g_peers = UsedSlots(); WriteStatus();
        return &s;
    }
    return nullptr;
}
static void FreeSlot(Slot& s, const char* why)
{
    printf("peer %s left (%s)\n", s.id.c_str(), why);
    closesocket(s.s); s = Slot{};
    g_peers = UsedSlots(); WriteStatus();
}

// ---- guest --------------------------------------------------------------------------------------------------------
static SOCKET g_guestSock = INVALID_SOCKET;
static EOS_ProductUserId g_owner = nullptr;
static bool g_haveGame = false;

static void UpdateLink()
{
    std::string l = "none";
    if (g_owner) { if (g_slot[0].link != EOS_ENetworkConnectionType::EOS_NCT_NoConnection) l = NetName(g_slot[0].link); }   // guest: its one link
    else for (const Slot& s : g_slot) if (s.used && s.link != EOS_ENetworkConnectionType::EOS_NCT_NoConnection) { l = NetName(s.link); break; }
    g_link = l; WriteStatus();
}

static void WatchP2P(bool host)
{
    EOS_HP2P p2p = EOS_Platform_GetP2PInterface(g_plat);
    EOS_P2P_SocketId s = Sock();
    EOS_P2P_AddNotifyPeerConnectionEstablishedOptions eo = {}; eo.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONESTABLISHED_API_LATEST; eo.LocalUserId = g_me; eo.SocketId = &s;
    EOS_P2P_AddNotifyPeerConnectionEstablished(p2p, &eo, nullptr, [](const EOS_P2P_OnPeerConnectionEstablishedInfo* i) {
        printf("connection with %s: %s (%s)\n", Puid(i->RemoteUserId).c_str(), NetName(i->NetworkType),
               i->ConnectionType == EOS_EConnectionEstablishedType::EOS_CET_Reconnection ? "reconnection" : "new");
        if (Slot* sl = FindSlot(i->RemoteUserId)) sl->link = i->NetworkType;
        else if (g_owner && Puid(g_owner) == Puid(i->RemoteUserId)) { g_slot[0].link = i->NetworkType; }
        UpdateLink();
    });
    EOS_P2P_AddNotifyPeerConnectionClosedOptions co = {}; co.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONCLOSED_API_LATEST; co.LocalUserId = g_me; co.SocketId = &s;
    EOS_P2P_AddNotifyPeerConnectionClosed(p2p, &co, nullptr, [](const EOS_P2P_OnRemoteConnectionClosedInfo* i) {
        printf("connection with %s closed (reason %d)\n", Puid(i->RemoteUserId).c_str(), (int)i->Reason);
        if (g_owner && Puid(g_owner) == Puid(i->RemoteUserId)) g_slot[0].link = EOS_ENetworkConnectionType::EOS_NCT_NoConnection;   // guest: EOS reconnects on the next send
        else if (Slot* sl = FindSlot(i->RemoteUserId)) FreeSlot(*sl, "closed");
        UpdateLink();
    });
    if (host) {
        EOS_P2P_AddNotifyPeerConnectionRequestOptions no = {}; no.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONREQUEST_API_LATEST; no.LocalUserId = g_me; no.SocketId = &s;
        EOS_P2P_AddNotifyPeerConnectionRequest(p2p, &no, nullptr, [](const EOS_P2P_OnIncomingConnectionRequestInfo* i) {
            if (!OpenSlot(i->RemoteUserId)) { ++g_st.refused; printf("refusing %s: %d of %d slots used\n", Puid(i->RemoteUserId).c_str(), UsedSlots(), g_players - 1); return; }
            EOS_P2P_AcceptConnectionOptions ao = {}; ao.ApiVersion = EOS_P2P_ACCEPTCONNECTION_API_LATEST; ao.LocalUserId = i->LocalUserId; ao.RemoteUserId = i->RemoteUserId; ao.SocketId = i->SocketId;
            printf("peer %s asks -> accept: %s\n", Puid(i->RemoteUserId).c_str(), EOS_EResult_ToString(EOS_P2P_AcceptConnection(EOS_Platform_GetP2PInterface(g_plat), &ao)));
        });
    }
}

// Waits up to 1 ms for a datagram from the game on any loopback socket, so one is forwarded the moment it arrives (K1:
// with a plain Sleep(1) each one waited for the next loop and then the next Tick; the PONG leg, sent right after a Pump,
// always waited the full loop, a +566 us bias in the clock offset on the direct path; docs/v2/design/eos-core.md).
static void WaitLocal(bool host)
{
    fd_set r; FD_ZERO(&r);
    if (host) { for (const Slot& s : g_slot) if (s.used) FD_SET(s.s, &r); }
    else if (g_guestSock != INVALID_SOCKET) FD_SET(g_guestSock, &r);
    if (!r.fd_count) { Sleep(1); return; }         // select() with no socket fails at once (WSAEINVAL)
    timeval tv = { 0, 1000 };
    select(0, &r, nullptr, nullptr, &tv);
}

static void PumpHostOut()
{
    uint8_t buf[2048];
    for (Slot& s : g_slot) {                       // game -> each remote
        if (!s.used) continue;
        for (;;) {
            sockaddr_in from = {}; int fl = sizeof(from);
            const int n = recvfrom(s.s, (char*)buf, sizeof(buf), 0, (sockaddr*)&from, &fl);
            if (n <= 0) break;
            if (from.sin_port != g_gameAddr.sin_port) { ++g_st.foreign; continue; }   // only the game's own socket
            ++g_st.udpIn;
            if (n > EOS_P2P_MAX_PACKET_SIZE) { ++g_st.tooBig; continue; }
            if (Send(s.puid, kDataChannel, buf, (uint32_t)n, EOS_EPacketReliability::EOS_PR_UnreliableUnordered)) ++g_st.p2pOut; else ++g_st.sendFail;
        }
    }
}

static void PumpHostIn()
{
    uint8_t buf[2048];
    for (;;) {                                     // remotes -> game
        EOS_ProductUserId from = nullptr; uint8_t ch = 0;
        const int n = Recv(&from, &ch, buf, sizeof(buf));
        if (n < 0) break;
        Slot* s = OpenSlot(from);
        if (!s) { ++g_st.refused; continue; }
        s->lastRxMs = NowMs();
        if (ch != kDataChannel) continue;          // control (the guest's hello) opens the slot, never game data
        ++g_st.p2pIn; NoteP2pIn();
        if (g_echo) { if (Send(from, ch, buf, (uint32_t)n, EOS_EPacketReliability::EOS_PR_UnreliableUnordered)) ++g_st.p2pOut; else ++g_st.sendFail; continue; }
        if (sendto(s->s, (const char*)buf, n, 0, (const sockaddr*)&g_gameAddr, sizeof(g_gameAddr)) == n) ++g_st.udpOut;
    }
    const double now = NowMs();
    for (Slot& s : g_slot) if (s.used && now - s.lastRxMs > 30000.0) FreeSlot(s, "silent 30 s");
}

static void PumpGuestOut()
{
    uint8_t buf[2048];
    for (;;) {                                     // game -> host
        sockaddr_in from = {}; int fl = sizeof(from);
        const int n = recvfrom(g_guestSock, (char*)buf, sizeof(buf), 0, (sockaddr*)&from, &fl);
        if (n <= 0) break;
        ++g_st.udpIn; g_gameAddr = from; g_haveGame = true;
        if (n > EOS_P2P_MAX_PACKET_SIZE) { ++g_st.tooBig; continue; }
        if (!g_owner) continue;
        if (Send(g_owner, kDataChannel, buf, (uint32_t)n, EOS_EPacketReliability::EOS_PR_UnreliableUnordered)) ++g_st.p2pOut; else ++g_st.sendFail;
    }
}

static void PumpGuestIn()
{
    uint8_t buf[2048];
    for (;;) {                                     // host -> game
        EOS_ProductUserId from = nullptr; uint8_t ch = 0;
        const int n = Recv(&from, &ch, buf, sizeof(buf));
        if (n < 0) break;
        if (!g_owner || Puid(from) != Puid(g_owner)) { ++g_st.foreign; continue; }
        if (ch != kDataChannel) continue;
        ++g_st.p2pIn; NoteP2pIn();
        if (g_haveGame && sendto(g_guestSock, (const char*)buf, n, 0, (const sockaddr*)&g_gameAddr, sizeof(g_gameAddr)) == n) ++g_st.udpOut;
    }
}

static std::string Clean(std::string s, size_t cap)
{
    for (char& c : s) if (c == '\t' || c == '\r' || c == '\n' || (unsigned char)c < 32) c = ' ';
    if (s.size() > cap) s.resize(cap);
    return s;
}

static bool WriteFileAtomic(const std::string& path, const std::string& text)
{
    const std::string tmp = path + ".tmp"; FILE* f = nullptr;
    if (fopen_s(&f, tmp.c_str(), "wb") != 0 || !f) return false;
    fwrite(text.data(), 1, text.size(), f); fclose(f);
    return MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

static std::string ExeDir()
{
    char p[MAX_PATH]; GetModuleFileNameA(nullptr, p, MAX_PATH);
    std::string s = p; const size_t k = s.find_last_of("\\/"); return k == std::string::npos ? "." : s.substr(0, k);
}

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2 || (strcmp(argv[1], "host") && strcmp(argv[1], "join") && strcmp(argv[1], "list"))) {
        printf("usage: eos_bridge host|join|list [options] (see the header of v2/eosbridge/main.cpp)\n");
        return 2;
    }
    const std::string mode = argv[1];
    const bool host = mode == "host", list = mode == "list";
    std::string name = "AC4 co-op", lobbyArg, codeArg, ver = AC4COOP_EOS_VER, relay = "allow", ini = ExeDir() + "\\eos.ini", cache = mode, outPath;
    int gamePort = 47801, bridgePort = 47900; DWORD parentPid = 0; bool priv = false, fresh = false;
    for (int i = 2; i < argc; ++i) {
        auto arg = [&](const char* k) { return !strcmp(argv[i], k) && i + 1 < argc; };
        if (arg("--name")) name = argv[++i];
        else if (arg("--players")) g_players = atoi(argv[++i]);
        else if (arg("--lobby")) lobbyArg = argv[++i];
        else if (arg("--code")) codeArg = argv[++i];
        else if (arg("--ver")) ver = argv[++i];
        else if (arg("--relay")) relay = argv[++i];
        else if (arg("--ini")) ini = argv[++i];
        else if (arg("--cache")) cache = argv[++i];
        else if (arg("--status")) g_statusPath = argv[++i];
        else if (arg("--out")) outPath = argv[++i];
        else if (arg("--parent")) parentPid = (DWORD)strtoul(argv[++i], nullptr, 10);
        else if (arg("--game-port")) gamePort = atoi(argv[++i]);
        else if (arg("--bridge-port")) bridgePort = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--private")) priv = true;
        else if (!strcmp(argv[i], "--fresh-identity")) fresh = true;
        else if (!strcmp(argv[i], "--echo")) g_echo = true;
    }
    if (g_players < 2) g_players = 2;
    if (g_players > kMaxSlots + 1) g_players = kMaxSlots + 1;
    for (char& c : codeArg) c = (char)toupper((unsigned char)c);
    name = Clean(name, 32);
    SetConsoleCtrlHandler(OnCtrl, TRUE);
    HANDLE parent = parentPid ? OpenProcess(SYNCHRONIZE, FALSE, parentPid) : nullptr;
    printf("eos_bridge %s ver=%s relay=%s players=%d%s%s\n", mode.c_str(), ver.c_str(), relay.c_str(), g_players, g_echo ? " ECHO" : "", fresh ? " FRESH-IDENTITY" : "");
    WriteStatus(true);

    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
    if (host) { g_gameAddr.sin_family = AF_INET; g_gameAddr.sin_port = htons((u_short)gamePort); inet_pton(AF_INET, "127.0.0.1", &g_gameAddr.sin_addr); }
    else if (!list) {
        g_guestSock = OpenLoopback(bridgePort);
        if (g_guestSock == INVALID_SOCKET) { SetState("failed-port"); return 1; }
        printf("guest: game -> 127.0.0.1:%d\n", bridgePort);
    }
    if (!StartPlatform(ini, ExeDir() + "\\cache\\" + cache)) { SetState("failed-platform"); return 1; }
    if (fresh && !DeleteDeviceId()) { SetState("failed-login"); return 1; }
    const std::string model = "ac4coop-" + cache;
    if (!Login(model.c_str())) { SetState("failed-login"); EOS_Platform_Release(g_plat); EOS_Shutdown(); return 1; }
    WatchAuthExpiration();

    int rc = 0;
    if (list) {
        std::vector<LobbyRow> rows;
        const bool ok = Search({ { EOS_LOBBY_SEARCH_BUCKET_ID, AC4COOP_EOS_BUCKET, 0, false }, { "VER", ver, 0, false }, { "BROWSE", "", 1, true } },
                               EOS_LOBBY_MAX_SEARCH_RESULTS, rows, nullptr);
        std::string text;
        for (const LobbyRow& r : rows) {
            char b[400];
            _snprintf_s(b, sizeof(b), _TRUNCATE, "L\t%s\t%s\t%u\t%u\t%s\t%s\n", r.id.c_str(), Clean(r.name, 32).c_str(), r.members, r.maxMembers, Clean(r.code, 8).c_str(), Clean(r.ver, 24).c_str());
            text += b;
        }
        text += ok ? "N\t" + std::to_string(rows.size()) + "\n" : "E\tsearch failed\n";
        if (!outPath.empty()) WriteFileAtomic(outPath, text);
        printf("%s", text.c_str());
        SetState(ok ? "listed" : "failed-search");
        rc = ok ? 0 : 1;
    } else {
        // 1 ms timer for the pump loop's Sleep(1): at Windows' default ~15.6 ms each bridge added 0-15.6 ms per packet
        // (E2 run 1: rtt 33-48 ms and clock offset swings of +-14 ms on one PC; docs/v2/design/eos-core.md).
        timeBeginPeriod(1);
        SetRelay(relay.c_str());
        WatchP2P(host);
        g_nat = QueryNat();
        double nextTry = 0, nextHello = 0, nextStat = NowMs() + 5000.0;
        bool ready = false;
        while (!g_quit) {
            // Game datagrams go out the moment they arrive: wait on the loopback sockets (<= 1 ms), queue them, then Tick
            // (which sends what was queued and receives). Only the receiving bridge's poll (0-1 ms) is left, the same
            // for both directions. Until K1 the loop was Tick; Pump; Sleep(1).
            WaitLocal(host);
            {
                static double lastLoop = 0;
                const double t = NowMs();
                if (lastLoop > 0 && t - lastLoop > g_loopMaxMs) g_loopMaxMs = t - lastLoop;
                lastLoop = t;
            }
            if (host) PumpHostOut(); else if (ready) PumpGuestOut();
            EOS_Platform_Tick(g_plat);
            if (parent && WaitForSingleObject(parent, 0) == WAIT_OBJECT_0) { printf("the game exited\n"); break; }
            if (g_authExpiring) {
                g_authExpiring = false;
                const std::string before = Puid(g_me);
                if (!Login(model.c_str())) printf("re-login failed (the current token stays until it expires)\n");
                else if (Puid(g_me) != before) printf("re-login gave another user %s (was %s)\n", Puid(g_me).c_str(), before.c_str());
            }
            const double now = NowMs();
            if (!ready && now >= nextTry) {
                if (host) {
                    if (CreateLobby((uint32_t)g_players, AC4COOP_EOS_BUCKET)) {
                        g_code = MakeCode();
                        if (SetLobbyAttrs({ { "VER", ver, 0, false }, { "NAME", name, 0, false }, { "CODE", g_code, 0, false }, { "BROWSE", "", priv ? 0 : 1, true } })) {
                            ready = true; SetState("hosting");
                            printf("hosting \"%s\" code %s lobby %s (%s)\n", name.c_str(), g_code.c_str(), g_lobbyId.c_str(), priv ? "private: code only" : "listed");
                        } else { LeaveLobby(true); g_code = "-"; }
                    }
                    if (!ready) { SetState("retrying"); nextTry = now + 15000.0; }
                } else {
                    const char* why = "notfound"; EOS_HLobbyDetails det = nullptr; std::vector<LobbyRow> rows;
                    if (!codeArg.empty()) {
                        if (Search({ { EOS_LOBBY_SEARCH_BUCKET_ID, AC4COOP_EOS_BUCKET, 0, false }, { "CODE", codeArg, 0, false } }, 1, rows, &det) && !rows.empty()) {
                            if (rows[0].ver != ver) why = "version";
                            else g_owner = JoinLobby(det, "", &why);
                        }
                        if (det) EOS_LobbyDetails_Release(det);
                    } else if (!lobbyArg.empty()) {
                        g_owner = JoinLobby(nullptr, lobbyArg, &why);
                    } else why = "notarget";
                    if (g_owner) {
                        if (Puid(g_owner) == Puid(g_me)) { why = "sameuser"; g_owner = nullptr; LeaveLobby(false); }
                    }
                    if (g_owner) {
                        g_slot[0].used = false;   // the guest tracks its one link in g_slot[0].link only
                        g_code = codeArg.empty() ? "-" : codeArg;
                        ready = true; g_peers = 1; SetState("joined");
                        printf("joined lobby %s, host %s\n", g_lobbyId.c_str(), Puid(g_owner).c_str());
                    } else {
                        printf("join failed: %s\n", why);
                        const bool final = !strcmp(why, "full") || !strcmp(why, "version") || !strcmp(why, "sameuser") || !strcmp(why, "notarget");
                        SetState((std::string(final ? "failed-" : "retrying-") + why).c_str());
                        nextTry = final ? 1e300 : now + 10000.0;
                    }
                }
            }
            if (ready && !host && now >= nextHello && g_slot[0].link == EOS_ENetworkConnectionType::EOS_NCT_NoConnection) {
                static const char hello[] = "AC4B-HELLO";   // opens the P2P link before game traffic (EOS connects on first send)
                Send(g_owner, kCtlChannel, hello, sizeof(hello), EOS_EPacketReliability::EOS_PR_ReliableOrdered);
                nextHello = now + 2000.0;
            }
            if (host) PumpHostIn(); else if (ready) PumpGuestIn();
            if (ready && g_link != "none" && g_state != "connected") SetState("connected");
            if (ready && g_link == "none" && g_state == "connected") SetState(host ? "hosting" : "joined");
            if (now >= nextStat) {
                nextStat = now + 5000.0;
                printf("[stats] state=%s link=%s peers=%d udpIn=%llu udpOut=%llu p2pIn=%llu p2pOut=%llu tooBig=%llu sendFail=%llu refused=%llu foreign=%llu loopMaxMs=%.1f rxGapMaxMs=%.1f\n",
                       g_state.c_str(), g_link.c_str(), g_peers, g_st.udpIn, g_st.udpOut, g_st.p2pIn, g_st.p2pOut, g_st.tooBig, g_st.sendFail, g_st.refused, g_st.foreign,
                       g_loopMaxMs, g_rxGapMaxMs);
                g_loopMaxMs = g_rxGapMaxMs = 0;
            }
        }
        LeaveLobby(host);
        timeEndPeriod(1);
        if (g_state.rfind("failed", 0) != 0) SetState("stopped");
    }
    EOS_Platform_Release(g_plat); EOS_Shutdown();
    if (g_guestSock != INVALID_SOCKET) closesocket(g_guestSock);
    for (Slot& s : g_slot) if (s.used) closesocket(s.s);
    WSACleanup();
    printf("shutdown done\n");
    return rc;
}

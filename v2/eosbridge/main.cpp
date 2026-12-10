// eos_bridge (v2) - the co-op connection: EOS lobbies (the server browser) and EOS P2P with Epic's relay as the fallback.
// docs/v2/design/eos-core.md. x64 (the EOS SDK ships no Win32 DLL); the x86 game talks to it over loopback UDP and keeps
// its protocol-v2 session unchanged.
//
//   eos_bridge host --name <s> [--players 2] [--private] [--game-port 47801]
//   eos_bridge join (--lobby <id> | --code <C>) [--bridge-port 47900]
//   eos_bridge list --out <file>                     one shot: L<TAB>id<TAB>name<TAB>members<TAB>max<TAB>code<TAB>ver, then N<TAB>count
//   common: [--ver v] [--relay allow|force|none] [--ini <eos.ini>] [--cache <tag>] [--status <file>] [--parent <pid>]
//           [--fresh-identity] (tests: a second copy on one PC) [--echo] (tests: send P2P data back, no game)
//           [--redundant 0|1|2] (each datagram twice: 1 on relayed links, 2 on every link; redundancy.h; [--budget pps]
//           for second copies). [--jam-guard] (also on with any --redundant): the relay-jam guards (eos-core.md K4/K5):
//           the jam watchdog, reopening a closed connection at once, the host's 15 s slot grace, [--out-queue-kb 64]
//           (0 = EOS's default queue); [--test-reset-at <s>] (tests: one watchdog reset)
//           [--timer-optout] opt out of Windows 11's timer-resolution throttling, so the 1 ms pump wait stays 1 ms while
//           the game's window is minimized (docs/v2/evidence/timer-2026-12-10.md; [Net] EosTimerOptOut)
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
#include "redundancy.h"
#include "../net/eosver.h"

static const uint8_t kDataChannel = 1, kCtlChannel = 2, kRedChannel = 3;   // 3: redundancy.h's sequenced copies
static int g_redMode = 0;   // --redundant: 0 off, 1 relayed links, 2 every link ([Net] EosRedundant; eos-core.md K3)
static bool g_guard = false;   // --jam-guard, or any --redundant: the relay-jam guards (eos-core.md K4/K5; [Net] EosJamGuard)
struct RedPeer { bool caps = false, sent = false; red::Tx tx; red::Rx rx; red::Budget budget; };
static const int     kMaxSlots = 7;

struct Stats { uint64_t udpIn, udpOut, p2pIn, p2pOut, tooBig, sendFail, refused, foreign; } g_st = {};
// Per 5 s stats line: the longest pump-loop period and the longest gap between P2P data packets received. A link drop
// with loopMaxMs small and rxGapMaxMs >= 500 on both bridges is the path (the relay), not a bridge stall (E2 run 4).
static double g_loopMaxMs = 0, g_rxGapMaxMs = 0, g_lastP2pInMs = 0;
// timer-2026-12-10.md: loops in the 5 s interval and how many took over 10 ms (a throttled 1 ms wait takes ~15.6 ms).
static uint64_t g_loops = 0, g_loopOver10 = 0;
static bool g_timerOptOut = false;   // --timer-optout ([Net] EosTimerOptOut)
// release-gate.md S-wave run 4: both bridges' loops stopped for 8.2 / 8.5 s at the same wall time while both games ticked
// at 60 Hz (S-wave gap 200 run 3). Each pass through the loop is split at fixed points; a pass with any part over 250 ms
// prints "[slow]" with every part's ms and the wall time, so the next stall names the call that held it.
static void SlowPass(const double* mark, int n, const char* const* names)
{
    bool slow = false; for (int k = 1; k < n; ++k) slow |= mark[k] - mark[k - 1] > 250.0;
    if (!slow) return;
    SYSTEMTIME lt; GetLocalTime(&lt);
    printf("[slow] wall=%02u:%02u:%02u.%03u", lt.wHour, lt.wMinute, lt.wSecond, lt.wMilliseconds);
    for (int k = 1; k < n; ++k) printf(" %s=%.1f", names[k], mark[k] - mark[k - 1]);
    printf("\n");
}
static uint64_t g_interrupts = 0, g_queueFull = 0, g_inQMax = 0, g_outQMax = 0;   // K2: cumulative / 5 s peak packet counts
// Relay jam (eos-core.md K4/K5): a per-peer budget for second copies (--budget pps, with --redundant), and with the guards
// (g_guard) a watchdog that closes a connection whose outgoing queue stopped draining (and asks for it again at once), and a
// small outgoing queue (--out-queue-kb; queued game state is stale in ~100 ms anyway).
static double g_budgetPps = 300.0;
static int g_outQueueKb = 64;
static red::JamWatch g_jam;
static uint64_t g_jamResets = 0;
static double g_jamQuietUntil = 0;
static double g_testResetAtMs = 0;           // --test-reset-at <s>: one watchdog reset that many seconds after start (K5)
static const double kSlotGraceMs = 15000.0;   // host: a closed connection keeps its slot (and loopback port) this long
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
struct Slot { bool used; EOS_ProductUserId puid; std::string id; SOCKET s; double lastRxMs; EOS_ENetworkConnectionType link; RedPeer red; double closedMs; };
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

static void Reopen(EOS_ProductUserId peer, const char* why)
{
    EOS_P2P_SocketId sid = Sock();
    EOS_P2P_AcceptConnectionOptions ao = {}; ao.ApiVersion = EOS_P2P_ACCEPTCONNECTION_API_LATEST; ao.LocalUserId = g_me; ao.RemoteUserId = peer; ao.SocketId = &sid;
    printf("reopen %s (%s): %s (t=%.0f ms)\n", Puid(peer).c_str(), why, EOS_EResult_ToString(EOS_P2P_AcceptConnection(EOS_Platform_GetP2PInterface(g_plat), &ao)), NowMs());
}

static void WatchP2P(bool host)
{
    EOS_HP2P p2p = EOS_Platform_GetP2PInterface(g_plat);
    EOS_P2P_SocketId s = Sock();
    EOS_P2P_AddNotifyPeerConnectionEstablishedOptions eo = {}; eo.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONESTABLISHED_API_LATEST; eo.LocalUserId = g_me; eo.SocketId = &s;
    EOS_P2P_AddNotifyPeerConnectionEstablished(p2p, &eo, nullptr, [](const EOS_P2P_OnPeerConnectionEstablishedInfo* i) {
        printf("connection with %s: %s (%s)\n", Puid(i->RemoteUserId).c_str(), NetName(i->NetworkType),
               i->ConnectionType == EOS_EConnectionEstablishedType::EOS_CET_Reconnection ? "reconnection" : "new");
        if (Slot* sl = FindSlot(i->RemoteUserId)) { sl->link = i->NetworkType; sl->closedMs = 0; }
        else if (g_owner && Puid(g_owner) == Puid(i->RemoteUserId)) { g_slot[0].link = i->NetworkType; }
        UpdateLink();
    });
    EOS_P2P_AddNotifyPeerConnectionClosedOptions co = {}; co.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONCLOSED_API_LATEST; co.LocalUserId = g_me; co.SocketId = &s;
    EOS_P2P_AddNotifyPeerConnectionClosed(p2p, &co, nullptr, [](const EOS_P2P_OnRemoteConnectionClosedInfo* i) {
        printf("connection with %s closed (reason %d)\n", Puid(i->RemoteUserId).c_str(), (int)i->Reason);
        bool ours = false;
        if (g_owner && Puid(g_owner) == Puid(i->RemoteUserId)) { g_slot[0].link = EOS_ENetworkConnectionType::EOS_NCT_NoConnection; ours = true; }   // guest: EOS reconnects on the next send
        else if (Slot* sl = FindSlot(i->RemoteUserId)) {
            // With the jam watchdog either side may close a connection that is to reopen at once: the slot (and the game's
            // view of the peer: its loopback port) waits kSlotGraceMs for the peer to send again (PumpHostIn).
            if (g_guard) { sl->link = EOS_ENetworkConnectionType::EOS_NCT_NoConnection; sl->closedMs = NowMs(); ours = true; }
            else FreeSlot(*sl, "closed");
        }
        // K5a run 1: after a close, sending alone did not reopen the link for ~30 s (the other side saw no request).
        // AcceptConnection is "accept or request": ask for the connection again at once, from both sides.
        if (ours && g_guard) Reopen(i->RemoteUserId, "closed");
        UpdateLink();
    });
    // Relay loss attribution (K2, docs/v2/design/eos-core.md): EOS's own interruption notice, and drops because the
    // incoming queue was full (we drain it every loop, so any count here is ours to fix).
    EOS_P2P_AddNotifyPeerConnectionInterruptedOptions io = {}; io.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONINTERRUPTED_API_LATEST; io.LocalUserId = g_me; io.SocketId = &s;
    EOS_P2P_AddNotifyPeerConnectionInterrupted(p2p, &io, nullptr, [](const EOS_P2P_OnPeerConnectionInterruptedInfo* i) {
        ++g_interrupts; printf("connection with %s interrupted (t=%.0f ms)\n", Puid(i->RemoteUserId).c_str(), NowMs());
    });
    EOS_P2P_AddNotifyIncomingPacketQueueFullOptions qo = {}; qo.ApiVersion = EOS_P2P_ADDNOTIFYINCOMINGPACKETQUEUEFULL_API_LATEST;
    EOS_P2P_AddNotifyIncomingPacketQueueFull(p2p, &qo, nullptr, [](const EOS_P2P_OnIncomingPacketQueueFullInfo* i) {
        if (g_queueFull++ == 0) printf("incoming packet queue full (%llu of %llu B)\n", i->PacketQueueCurrentSizeBytes, i->PacketQueueMaxSizeBytes);
    });
    if (host) {
        EOS_P2P_AddNotifyPeerConnectionRequestOptions no = {}; no.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONREQUEST_API_LATEST; no.LocalUserId = g_me; no.SocketId = &s;
        EOS_P2P_AddNotifyPeerConnectionRequest(p2p, &no, nullptr, [](const EOS_P2P_OnIncomingConnectionRequestInfo* i) {
            if (!OpenSlot(i->RemoteUserId)) { ++g_st.refused; printf("refusing %s: %d of %d slots used\n", Puid(i->RemoteUserId).c_str(), UsedSlots(), g_players - 1); return; }
            EOS_P2P_AcceptConnectionOptions ao = {}; ao.ApiVersion = EOS_P2P_ACCEPTCONNECTION_API_LATEST; ao.LocalUserId = i->LocalUserId; ao.RemoteUserId = i->RemoteUserId; ao.SocketId = i->SocketId;
            printf("peer %s asks -> accept: %s\n", Puid(i->RemoteUserId).c_str(), EOS_EResult_ToString(EOS_P2P_AcceptConnection(EOS_Platform_GetP2PInterface(g_plat), &ao)));
        });
    } else if (g_guard) {
        // Guest with the jam guards: accept its host's request (after a reset the host asks; without a bound notice EOS
        // ignores the request). Anyone else is not answered.
        EOS_P2P_AddNotifyPeerConnectionRequestOptions no = {}; no.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONREQUEST_API_LATEST; no.LocalUserId = g_me; no.SocketId = &s;
        EOS_P2P_AddNotifyPeerConnectionRequest(p2p, &no, nullptr, [](const EOS_P2P_OnIncomingConnectionRequestInfo* i) {
            if (!g_owner || Puid(g_owner) != Puid(i->RemoteUserId)) { printf("ignoring a connection request from %s (not the host)\n", Puid(i->RemoteUserId).c_str()); return; }
            Reopen(i->RemoteUserId, "host asks");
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

// ---- relay redundancy (redundancy.h; eos-core.md K3) ---------------------------------------------------------------
static bool RedOn(const RedPeer& r, EOS_ENetworkConnectionType link)
{
    return g_redMode && r.caps && (g_redMode == 2 || link == EOS_ENetworkConnectionType::EOS_NCT_RelayedConnection);
}
// One game datagram to a peer: sequenced + a second copy kCopyDelayMs later when redundancy is on for that link, else
// once on the plain data channel. p2pOut counts game datagrams (not copies), so the bridges' counters still compare.
static void SendData(EOS_ProductUserId to, RedPeer& r, EOS_ENetworkConnectionType link, const uint8_t* d, uint32_t n)
{
    if (RedOn(r, link) && n <= red::kMaxPayload) {
        uint8_t pkt[red::kMaxPacket];
        const double now = NowMs();
        const uint32_t m = r.tx.First(d, n, now, pkt);
        r.budget.ratePps = g_budgetPps; r.budget.SpendFirst(now);
        if (Send(to, kRedChannel, pkt, m, EOS_EPacketReliability::EOS_PR_UnreliableUnordered)) ++g_st.p2pOut; else ++g_st.sendFail;
        return;
    }
    if (Send(to, kDataChannel, d, n, EOS_EPacketReliability::EOS_PR_UnreliableUnordered)) ++g_st.p2pOut; else ++g_st.sendFail;
}
static void FlushCopies(EOS_ProductUserId to, RedPeer& r)
{
    const double now = NowMs();
    while (const red::Tx::Item* it = r.tx.Due(now)) {
        if (!r.budget.AllowCopy(now)) continue;   // over the budget: this copy is dropped (counted in budget.over)
        if (!Send(to, kRedChannel, it->data, it->len, EOS_EPacketReliability::EOS_PR_UnreliableUnordered)) ++g_st.sendFail;
    }
}
// The handshake: our kHello once per peer, on first contact; a kHello from the peer is answered with kAck (and from a
// peer we knew, it restarted: its numbers start again). Only a peer that sent either gets redundant packets.
static void Greet(EOS_ProductUserId to, RedPeer& r)
{
    if (!g_redMode || r.sent) return;
    r.sent = true;
    Send(to, kCtlChannel, red::kHello, sizeof(red::kHello), EOS_EPacketReliability::EOS_PR_ReliableOrdered);
}
static void OnCtl(EOS_ProductUserId from, RedPeer& r, const uint8_t* b, int n)
{
    if (!g_redMode) return;
    const bool hello = n == (int)sizeof(red::kHello) && !memcmp(b, red::kHello, n);
    const bool ack = n == (int)sizeof(red::kAck) && !memcmp(b, red::kAck, n);
    if (!hello && !ack) return;
    if (hello) {
        if (r.caps) { r.rx.Reset(); printf("peer %s: redundancy hello again (restarted) - receive window reset\n", Puid(from).c_str()); }
        r.sent = true;
        Send(from, kCtlChannel, red::kAck, sizeof(red::kAck), EOS_EPacketReliability::EOS_PR_ReliableOrdered);
    }
    if (!r.caps) printf("peer %s: redundancy capable (%s)\n", Puid(from).c_str(), hello ? "hello" : "ack");
    r.caps = true;
}
// A datagram from the peer, either channel: false = drop it (a duplicate copy, too old, or not data).
static bool TakeData(RedPeer& r, uint8_t ch, uint8_t*& d, int& n)
{
    if (ch == kDataChannel) return true;
    if (ch != kRedChannel || n < (int)red::kHeader) return false;
    uint32_t seq; bool copy; red::GetHeader(d, &seq, &copy);
    if (!r.rx.Accept(seq, copy)) return false;
    d += red::kHeader; n -= (int)red::kHeader;
    return true;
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
            SendData(s.puid, s.red, s.link, buf, (uint32_t)n);
        }
        FlushCopies(s.puid, s.red);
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
        s->lastRxMs = NowMs(); s->closedMs = 0;
        if (ch == kCtlChannel) OnCtl(from, s->red, buf, n);
        Greet(from, s->red);
        uint8_t* d = buf; int m = n;
        if (!TakeData(s->red, ch, d, m)) continue;   // control (the guest's hello) opens the slot, never game data
        ++g_st.p2pIn; NoteP2pIn();
        if (g_echo) { SendData(from, s->red, s->link, d, (uint32_t)m); continue; }
        if (sendto(s->s, (const char*)d, m, 0, (const sockaddr*)&g_gameAddr, sizeof(g_gameAddr)) == m) ++g_st.udpOut;
    }
    const double now = NowMs();
    for (Slot& s : g_slot) {
        if (s.used && s.closedMs > 0 && now - s.closedMs > kSlotGraceMs) FreeSlot(s, "closed");
        else if (s.used && now - s.lastRxMs > 30000.0) FreeSlot(s, "silent 30 s");
    }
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
        SendData(g_owner, g_slot[0].red, g_slot[0].link, buf, (uint32_t)n);
    }
    if (g_owner) FlushCopies(g_owner, g_slot[0].red);
}

static void PumpGuestIn()
{
    uint8_t buf[2048];
    for (;;) {                                     // host -> game
        EOS_ProductUserId from = nullptr; uint8_t ch = 0;
        const int n = Recv(&from, &ch, buf, sizeof(buf));
        if (n < 0) break;
        if (!g_owner || Puid(from) != Puid(g_owner)) { ++g_st.foreign; continue; }
        RedPeer& r = g_slot[0].red;   // the guest's one peer (g_slot[0] carries its link too)
        if (ch == kCtlChannel) OnCtl(from, r, buf, n);
        Greet(from, r);
        uint8_t* d = buf; int m = n;
        if (!TakeData(r, ch, d, m)) continue;
        ++g_st.p2pIn; NoteP2pIn();
        if (g_haveGame && sendto(g_guestSock, (const char*)d, m, 0, (const sockaddr*)&g_gameAddr, sizeof(g_gameAddr)) == m) ++g_st.udpOut;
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
        else if (arg("--redundant")) { g_redMode = atoi(argv[++i]); if (g_redMode < 0 || g_redMode > 2) g_redMode = 0; }
        else if (!strcmp(argv[i], "--jam-guard")) g_guard = true;
        else if (arg("--budget")) g_budgetPps = atof(argv[++i]);
        else if (arg("--out-queue-kb")) g_outQueueKb = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--timer-optout")) g_timerOptOut = true;
        else if (arg("--test-reset-at")) g_testResetAtMs = NowMs() + 1000.0 * atof(argv[++i]);
    }
    if (g_redMode) g_guard = true;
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
        if (g_timerOptOut) {
            // Windows 11 stops honouring a process's timeBeginPeriod while its (or, for this windowless child, the game's)
            // window is minimized: the 1 ms wait became ~15.6 ms and biased the clock (timer-2026-12-10.md). Opting out of
            // power throttling for timer resolution (and execution speed) keeps it; StateMask 0 = never throttle.
            PROCESS_POWER_THROTTLING_STATE ps = {};
            ps.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
            ps.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION | PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
            ps.StateMask = 0;
            if (SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &ps, sizeof(ps))) printf("timer opt-out: ok\n");
            else printf("timer opt-out: error %lu\n", GetLastError());
        }
        SetRelay(relay.c_str());
        WatchP2P(host);
        if (g_guard && g_outQueueKb > 0) {
            EOS_P2P_SetPacketQueueSizeOptions so = {}; so.ApiVersion = EOS_P2P_SETPACKETQUEUESIZE_API_LATEST;
            so.IncomingPacketQueueMaxSizeBytes = EOS_P2P_MAX_QUEUE_SIZE_UNLIMITED; so.OutgoingPacketQueueMaxSizeBytes = (uint64_t)g_outQueueKb * 1024;
            printf("outgoing packet queue %d KB: %s\n", g_outQueueKb, EOS_EResult_ToString(EOS_P2P_SetPacketQueueSize(EOS_Platform_GetP2PInterface(g_plat), &so)));
        }
        g_nat = QueryNat();
        double nextTry = 0, nextHello = 0, nextStat = NowMs() + 5000.0;
        bool ready = false;
        while (!g_quit) {
            // Game datagrams go out the moment they arrive: wait on the loopback sockets (<= 1 ms), queue them, then Tick
            // (which sends what was queued and receives). Only the receiving bridge's poll (0-1 ms) is left, the same
            // for both directions. Until K1 the loop was Tick; Pump; Sleep(1).
            double mark[8]; int nm = 0; mark[nm++] = NowMs();
            static double s_passEnd = 0;   // the rest of the last pass (state / status file, the stats print) is the "tail"
            if (s_passEnd > 0 && mark[0] - s_passEnd > 250.0) { SYSTEMTIME lt; GetLocalTime(&lt); printf("[slow] wall=%02u:%02u:%02u.%03u tail=%.1f\n", lt.wHour, lt.wMinute, lt.wSecond, lt.wMilliseconds, mark[0] - s_passEnd); }
            static const char* const kPart[8] = { "start", "wait", "pumpOut", "tick", "auth", "lobby", "queue", "pumpIn" };
            WaitLocal(host);
            mark[nm++] = NowMs();
            {
                static double lastLoop = 0;
                const double t = NowMs();
                if (lastLoop > 0 && t - lastLoop > g_loopMaxMs) g_loopMaxMs = t - lastLoop;
                if (lastLoop > 0) { ++g_loops; if (t - lastLoop > 10.0) ++g_loopOver10; }
                lastLoop = t;
            }
            if (host) PumpHostOut(); else if (ready) PumpGuestOut();
            mark[nm++] = NowMs();
            EOS_Platform_Tick(g_plat);
            mark[nm++] = NowMs();
            if (parent && WaitForSingleObject(parent, 0) == WAIT_OBJECT_0) { printf("the game exited\n"); break; }
            if (g_authExpiring) {
                g_authExpiring = false;
                const std::string before = Puid(g_me);
                if (!Login(model.c_str())) printf("re-login failed (the current token stays until it expires)\n");
                else if (Puid(g_me) != before) printf("re-login gave another user %s (was %s)\n", Puid(g_me).c_str(), before.c_str());
            }
            mark[nm++] = NowMs();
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
                        g_slot[0].red = RedPeer{};   // a new host: the handshake and the numbers start again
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
            mark[nm++] = NowMs();
            {   // queue depth after the Tick, before we drain: the peak tells whether EOS held packets back
                EOS_P2P_GetPacketQueueInfoOptions qo = {}; qo.ApiVersion = EOS_P2P_GETPACKETQUEUEINFO_API_LATEST; EOS_P2P_PacketQueueInfo qi = {};
                if (EOS_P2P_GetPacketQueueInfo(EOS_Platform_GetP2PInterface(g_plat), &qo, &qi) == EOS_EResult::EOS_Success) {
                    if (qi.IncomingPacketQueueCurrentPacketCount > g_inQMax) g_inQMax = qi.IncomingPacketQueueCurrentPacketCount;
                    if (qi.OutgoingPacketQueueCurrentPacketCount > g_outQMax) g_outQMax = qi.OutgoingPacketQueueCurrentPacketCount;
                    static double nextJam = 0;
                    if (g_guard && now >= nextJam) {
                        nextJam = now + 1000.0;
                        bool linked = false;   // only a connected link: while EOS connects, packets wait in the queue by design
                        if (host) { for (const Slot& s : g_slot) linked |= s.used && s.link != EOS_ENetworkConnectionType::EOS_NCT_NoConnection; }
                        else linked = g_owner && g_slot[0].link != EOS_ENetworkConnectionType::EOS_NCT_NoConnection;
                        const bool test = g_testResetAtMs > 0 && linked && now >= g_testResetAtMs;   // K5: the heal path on demand
                        if (test) g_testResetAtMs = 0;
                        if (!test && (!linked || now < g_jamQuietUntil)) g_jam.Clear();
                        else if (test || g_jam.Sample(qi.OutgoingPacketQueueCurrentPacketCount, g_sendAdded, g_sendRefused)) {
                            ++g_jamResets;
                            if (test) printf("[jam] TEST reset (--test-reset-at) - closing the connection to reopen it (t=%.0f ms)\n", now);
                            else printf("[jam] outgoing queue stuck: %llu packets, %llu of %llu queued left in 3 s - closing the connection to reopen it (t=%.0f ms)\n",
                                        qi.OutgoingPacketQueueCurrentPacketCount, g_jam.lastDrained, g_jam.lastTries, now);
                            EOS_P2P_SocketId sid = Sock();
                            EOS_P2P_CloseConnectionOptions cc = {}; cc.ApiVersion = EOS_P2P_CLOSECONNECTION_API_LATEST; cc.LocalUserId = g_me; cc.SocketId = &sid;
                            if (host) { for (const Slot& s : g_slot) if (s.used) { cc.RemoteUserId = s.puid; EOS_P2P_CloseConnection(EOS_Platform_GetP2PInterface(g_plat), &cc); } }
                            else { cc.RemoteUserId = g_owner; EOS_P2P_CloseConnection(EOS_Platform_GetP2PInterface(g_plat), &cc); }
                            g_jam.Clear(); g_jamQuietUntil = now + 10000.0;
                        }
                    }
                }
            }
            mark[nm++] = NowMs();
            if (host) PumpHostIn(); else if (ready) PumpGuestIn();
            mark[nm++] = NowMs();
            SlowPass(mark, nm, kPart);
            s_passEnd = NowMs();
            if (ready && g_link != "none" && g_state != "connected") SetState("connected");
            if (ready && g_link == "none" && g_state == "connected") SetState(host ? "hosting" : "joined");
            if (now >= nextStat) {
                nextStat = now + 5000.0;
                SYSTEMTIME lt; GetLocalTime(&lt);
                printf("[stats] state=%s link=%s peers=%d udpIn=%llu udpOut=%llu p2pIn=%llu p2pOut=%llu tooBig=%llu sendFail=%llu refused=%llu foreign=%llu loopMaxMs=%.1f rxGapMaxMs=%.1f interrupts=%llu queueFull=%llu inQMax=%llu outQMax=%llu wall=%02u:%02u:%02u.%03u loops=%llu loopOver10=%llu\n",
                       g_state.c_str(), g_link.c_str(), g_peers, g_st.udpIn, g_st.udpOut, g_st.p2pIn, g_st.p2pOut, g_st.tooBig, g_st.sendFail, g_st.refused, g_st.foreign,
                       g_loopMaxMs, g_rxGapMaxMs, g_interrupts, g_queueFull, g_inQMax, g_outQMax,
                       lt.wHour, lt.wMinute, lt.wSecond, lt.wMilliseconds, g_loops, g_loopOver10);
                if (g_redMode || g_guard) {   // K3: summed over this bridge's peers (host: its slots; guest: g_slot[0])
                    uint64_t f = 0, rv = 0, du = 0, lo = 0, ol = 0, cp = 0, sk = 0, ob = 0; int caps = 0, on = 0;
                    for (int k = 0; k < kMaxSlots; ++k) {
                        const Slot& s = g_slot[k];
                        if (host ? !s.used : k != 0) continue;
                        f += s.red.rx.first; rv += s.red.rx.rec; du += s.red.rx.dup; lo += s.red.rx.lost; ol += s.red.rx.old;
                        cp += s.red.tx.copies; sk += s.red.tx.skipped; ob += s.red.budget.over; caps += s.red.caps; on += RedOn(s.red, s.link);
                    }
                    // copies = second copies due; overBudget of them were not sent; skipped = never queued (ring full)
                    printf("[red] mode=%d caps=%d on=%d first=%llu rec=%llu dup=%llu lost=%llu old=%llu copies=%llu skipped=%llu overBudget=%llu jamResets=%llu\n",
                           g_redMode, caps, on, f, rv, du, lo, ol, cp, sk, ob, g_jamResets);
                }
                g_loopMaxMs = g_rxGapMaxMs = 0; g_inQMax = g_outQMax = 0; g_loops = g_loopOver10 = 0;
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

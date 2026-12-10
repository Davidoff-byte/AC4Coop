#include <winsock2.h>   // before anything that pulls in windows.h (winsock.h would clash)
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <windows.h>
#include <process.h>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)   // mstcpip.h value; not declared for this SDK target
#endif

#include "net.h"
#include "lobby.h"
#include "lobby_ui.h"
#include "lobbycode.h"
#include "eosctl.h"
#include "hostclock.h"
#include "session.h"
#include "stun.h"
#include "../core/spin.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/spsc.h"
#include "../core/tick.h"
#include "../engine/world.h"
#include "blob.h"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace v2::net {
namespace {

// ---- tick <-> net rings ---------------------------------------------------------------------------------------------
struct OutState { uint16_t n; uint8_t body[kMaxDatagram - kHeaderBytes]; };
struct OutEvent { uint8_t peer; Event ev; };
Spsc<OutState, 64>   g_outState;     // tick -> net
Spsc<OutEvent, 1024> g_outEvents;
Spsc<InRecord, 2048> g_inRecords;    // net -> tick
Spsc<InEvent, 1024>  g_inEvents;
std::atomic<uint32_t> g_outDropped{0}, g_inDropped{0}, g_unhandled{0}, g_idleDropped{0};
// STATE records are dropped while the tick does not drain (title, loading): newest-wins data, and a copy that entered
// the world later took in 261 stale records at once (S-link 2026-11-28 18:01). Events always queue (reliable).
std::atomic<uint64_t> g_lastDrainUs{0};
constexpr uint64_t    kIdleUs = 1000000;

RecordFn g_recordFn[256] = {};
uint32_t g_blobBadLogged = 0;   // net thread
EventFn  g_eventFn[64] = {};

// ---- published by the net thread -----------------------------------------------------------------------------------
std::atomic<int>      g_isHost{0};
std::atomic<int>      g_self{kNoPeer};
std::atomic<uint32_t> g_liveMask{0};
std::atomic<int>      g_synced{0};
HostClock             g_hc;   // host time (hostclock.h; [Net] JoinerClock)

SOCKET   g_sock = INVALID_SOCKET;
WSAEVENT g_sockEvent = WSA_INVALID_EVENT;
HANDLE   g_wake = nullptr;
HANDLE   g_thread = nullptr;
std::atomic<int> g_stop{0};
// Heap, not a static: its non-zero member initializers would put ~170 KB of image into the ASI's .data.
Session* g_session = nullptr;
HANDLE   g_slotMutex = nullptr;

// ---- lobby host thread <-> net thread: one STUN Binding request through the game socket ------------------------------
// net/lobby.cpp fills the slot and posts it; the net thread sends it and takes the answer off the shared socket by its
// header (stun::LooksLikeStun: byte 0 top bits 00 + the cookie; a v2 datagram starts with 'A' = 0x41 and cannot pass).
// Touched a few times a minute, so a plain lock; the net thread takes it only when something was posted or arrived.
enum StunState : int { kStunIdle, kStunPosted, kStunSent, kStunDone };
struct StunSlot { int state = kStunIdle; uint32_t srvIp = 0; uint16_t srvPort = 0; uint8_t tid[12] = {}; uint32_t ip = 0; uint16_t port = 0; };
SRWLOCK               g_stunLock = SRWLOCK_INIT;
StunSlot              g_stun;
std::atomic<int>      g_stunPosted{0};
std::atomic<uint32_t> g_stunStray{0};    // STUN-shaped datagrams that answered nothing outstanding

void StunSendPosted() {   // net thread
    if (!g_stunPosted.exchange(0)) return;
    uint8_t req[stun::kRequestBytes]; sockaddr_in to{}; bool send = false;
    AcquireSRWLockExclusive(&g_stunLock);
    if (g_stun.state == kStunPosted) {
        stun::BuildRequest(req, g_stun.tid);
        to.sin_family = AF_INET; to.sin_port = htons(g_stun.srvPort); to.sin_addr.S_un.S_addr = htonl(g_stun.srvIp);
        g_stun.state = kStunSent; send = true;
    }
    ReleaseSRWLockExclusive(&g_stunLock);
    if (send && sendto(g_sock, (const char*)req, (int)sizeof(req), 0, (const sockaddr*)&to, sizeof(to)) == SOCKET_ERROR)
        LOGW("[Lobby] STUN request not sent: error %d\n", WSAGetLastError());
}

void StunReceive(const sockaddr_in& from, const uint8_t* p, size_t n) {   // net thread
    const uint32_t ip = ntohl(from.sin_addr.S_un.S_addr); const uint16_t port = ntohs(from.sin_port);
    bool taken = false;
    AcquireSRWLockExclusive(&g_stunLock);
    if (g_stun.state == kStunSent && ip == g_stun.srvIp && port == g_stun.srvPort &&
        stun::ParseResponse(p, n, g_stun.tid, &g_stun.ip, &g_stun.port)) { g_stun.state = kStunDone; taken = true; }
    ReleaseSRWLockExclusive(&g_stunLock);
    if (!taken) LOGD("[Lobby] STUN-shaped datagram from %u.%u.%u.%u:%u answered nothing outstanding (%u so far)\n",
                     ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255, port, g_stunStray.fetch_add(1) + 1);
}

// The instance slot on this PC (v1 net.cpp:160-205 DetectInstanceSlot): the creator of the named mutex is slot 1, a
// later copy takes the first of _s2.._s4 it creates. The handles stay open for the process: they are the markers.
int InstanceSlot() {
    SetLastError(0);
    g_slotMutex = CreateMutexW(nullptr, FALSE, L"AC4Coop2_InstanceSlot");
    if (g_slotMutex && GetLastError() != ERROR_ALREADY_EXISTS) return 1;
    for (int k = 2; k <= 4; ++k) {
        wchar_t nm[48]; swprintf_s(nm, L"AC4Coop2_InstanceSlot_s%d", k);
        SetLastError(0);
        HANDLE h = CreateMutexW(nullptr, FALSE, nm);
        if (!h) continue;
        if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(h); continue; }
        return k;
    }
    return 4;
}

bool ParseIp(const char* s, uint32_t& ip) {
    IN_ADDR a{};
    if (!s || !*s || inet_pton(AF_INET, s, &a) != 1) return false;
    ip = ntohl(a.S_un.S_addr);
    return true;
}

const char* IpText(uint32_t ip, char* buf, size_t cap) {
    _snprintf_s(buf, cap, _TRUNCATE, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
    return buf;
}

// ---- join target (lobby): set by Start and by JoinByCode (lobby UI thread, F8), applied by the net thread --------------
bool                  g_joinMode = false;     // [Net] Mode=join (set once in Start)
uint64_t g_delayedJoin = 0, g_delayedJoinAtUs = 0;   // [Dev] JoinDelayMs: set in Start, read by the net thread (started after)
std::atomic<uint64_t> g_retarget{0};          // 1 << 48 | ip << 16 | port: a new host for the not-yet-joined session
SRWLOCK               g_joinLock = SRWLOCK_INIT;
char                  g_joinText[32] = {};    // the code (or ip:port) HELLO goes to; "" = idle

void SetJoinText(const char* t) {
    AcquireSRWLockExclusive(&g_joinLock);
    strncpy_s(g_joinText, t, _TRUNCATE);
    ReleaseSRWLockExclusive(&g_joinLock);
}

// A typed or pasted code -> a unicast host (canon = the code as it is shown). False with the reason otherwise.
bool CodeToHost(const char* text, uint32_t& ip, uint16_t& port, char (&canon)[lobbycode::kTextBytes], char* why, size_t whyN) {
    uint32_t dip = 0; uint16_t dport = 0;
    if (!lobbycode::Decode(text, &dip, &dport)) {
        _snprintf_s(why, whyN, _TRUNCATE, "\"%.40s\" is not a valid code (12 symbols XXXX-XXXX-XXXX with a check: a typo?)", text);
        return false;
    }
    lobbycode::Encode(dip, dport, canon);
    if (!dip || !dport || (dip >> 28) >= 0xE) {   // 0.0.0.0, port 0, multicast 224/4, reserved 240/4 + broadcast
        char ipb[20];
        _snprintf_s(why, whyN, _TRUNCATE, "%s decodes to %s:%u, not a host address", canon, IpText(dip, ipb, sizeof(ipb)), dport);
        return false;
    }
    ip = dip; port = dport;
    return true;
}

// [Net] Mode=join + JoinCode (docs/design/lobby-code.md, the guest): a valid code names the host and overrides
// PeerIP/PeerPort; an invalid code, or one that names no unicast host, leaves the joiner idle (socket up, nothing sent,
// the session never says HELLO) until F8 joins a code from the clipboard. An empty code keeps PeerIP/PeerPort.
enum class JoinTarget { kPeerIp, kCode, kIdle };

JoinTarget JoinCodeTarget(const Config& c, uint32_t& ip, uint16_t& port) {
    if (!c.joinCode[0]) return JoinTarget::kPeerIp;
    char canon[lobbycode::kTextBytes], why[160], ipb[20];
    if (!CodeToHost(c.joinCode, ip, port, canon, why, sizeof(why))) {
        LOGE("[Lobby] JoinCode %s - nothing sent, link idle (copy the host's code and press F8 in the game)\n", why);
        return JoinTarget::kIdle;
    }
    LOGI("[Lobby] JoinCode %s -> host %s:%u (overrides PeerIP=%s PeerPort=%d)\n", canon, IpText(ip, ipb, sizeof(ipb)),
         port, c.peerIp, c.peerPort);
    SetJoinText(canon);
    return JoinTarget::kCode;
}

// ---- the session's outputs, on the net thread ----------------------------------------------------------------------
struct Sink : SessionSink {
    uint64_t sent = 0, sendErr = 0, records = 0, events = 0;
    uint64_t txBytes = 0, rxBytes = 0, rxDatagrams = 0; uint32_t txMax = 0, rxMax = 0;   // net thread only ([Stats] netbytes)
    void Send(const Addr& to, const uint8_t* p, size_t n) override {
        sockaddr_in sa{}; sa.sin_family = AF_INET; sa.sin_port = htons(to.port); sa.sin_addr.S_un.S_addr = htonl(to.ip);
        if (sendto(g_sock, (const char*)p, (int)n, 0, (const sockaddr*)&sa, sizeof(sa)) == SOCKET_ERROR) ++sendErr; else { ++sent; txBytes += n; if (n > txMax) txMax = (uint32_t)n; }
    }
    void OnRecord(uint8_t peer, uint64_t stampUs, const Record& r) override {
        const uint64_t drained = g_lastDrainUs.load(std::memory_order_relaxed);
        if (!drained || clock::NowUs() - drained > kIdleUs) { g_idleDropped.fetch_add(1); return; }
        InRecord* s = g_inRecords.Reserve();
        if (!s) { g_inDropped.fetch_add(1); return; }
        s->peer = peer; s->stampUs = stampUs; s->rec = r; g_inRecords.Commit(); ++records;
    }
    bool CanTakeEvent() override { return g_inEvents.Reserve() != nullptr; }   // the producer's own reserve (not committed)
    void OnEvent(uint8_t peer, const Event& e) override {
        uint8_t chan = 0;   // net/blob takes its own events here, on the net thread (it works at the title menu)
        switch (blob::OnEvent(peer, e, &chan)) {
            case blob::In::kNotBlob: break;
            case blob::In::kTaken: return;
            case blob::In::kBad: if (g_blobBadLogged++ < 20) LOGW("[Blob] event type %u from peer %u refused (channel %u)\n", e.type, peer, chan); return;
            case blob::In::kComplete: {
                blob::Got g; blob::Latest(chan, g);
                LOGI("[Blob] received channel %u version %u size %u crc %08X tag %d from peer %u\n", chan, g.version, g.size, g.crc, (int)g.tag, peer);
                return;
            }
        }
        // Reliable delivery ends here: a full ring would lose an event the sender considers delivered. 1024 deep, drained
        // every tick; a drop is counted and logged.
        InEvent* s = g_inEvents.Reserve();
        if (!s) { g_inDropped.fetch_add(1); LOGE("[Net] event ring full: event type %u from peer %u lost\n", e.type, peer); return; }
        s->peer = peer; s->ev = e; g_inEvents.Commit(); ++events;
    }
    void OnLink(uint8_t peer, bool up, uint32_t gapMs) override {
        if (up) g_liveMask.fetch_or(1u << peer); else g_liveMask.fetch_and(~(1u << peer));
        LOGI("[Net] link %s peer %u (%s %u ms)\n", up ? "up" : "down", peer, up ? "after" : "silent", gapMs);
    }
    void OnPeer(uint8_t peer, bool joined, uint32_t session) override {
        if (joined) g_liveMask.fetch_or(1u << peer); else g_liveMask.fetch_and(~(1u << peer));
        LOGI("[Net] peer %u %s (session %08X, self %u)\n", peer, joined ? "joined" : "left", session, g_session->SelfId());
        if (!joined) LOGI("[Net] peer %u left because: %s\n", peer, g_session->LastLeave());   // own line: the line above is judged
        g_self.store(g_session->SelfId());
        blob::OnPeer(peer, joined);
    }
};
Sink g_sink;

uint32_t g_clockStepsLogged = 0;
bool PostToSession(uint8_t peer, const Event& e) { return g_session->PostEvent(peer, e); }   // net/blob's sender
bool     g_wasSynced = false;

void Publish() {
    g_self.store(g_session->SelfId());
    const bool synced = g_session->HostClockSynced();
    g_synced.store(synced ? 1 : 0);
    const int64_t before = g_hc.offsetUs.load(), off = g_session->HostOffsetUs();
    if (g_hc.Publish(synced, off)) {
        if (g_hc.joinerClock && synced && !g_wasSynced && !g_isHost.load())
            LOGI("[Net] host clock synced: offset %lld us (was %lld): host time %llu us\n", (long long)off, (long long)before,
                 (unsigned long long)(clock::NowUs() + (uint64_t)off));
    }
    g_wasSynced = synced;
    const uint32_t n = g_hc.steps.load();
    if (n != g_clockStepsLogged) {
        g_clockStepsLogged = n;
        LOGW("[Net] host time stepped back %lld us (JoinerClock; %u step(s))\n", (long long)g_hc.lastStepUs.load(), n);
    }
}

void LogStats(uint64_t now, uint64_t& last) {
    if (now - last < 5000000) return;
    last = now;
    for (uint8_t id = 0; id < kMaxPeers; ++id) {
        PeerStats st;
        if (!g_session->Stats(id, st)) continue;
        LOGI("[Stats] net peer=%u live=%d rx=%llu tx=%llu lost=%llu late=%llu stale=%llu downs=%llu rtt=%u offset=%lld sync=%d "
             "evPending=%u evResent=%llu outDrop=%u inDrop=%u idleDrop=%u sendErr=%llu\n",
             id, st.live ? 1 : 0, (unsigned long long)st.rxDatagrams, (unsigned long long)st.txDatagrams,
             (unsigned long long)st.lost, (unsigned long long)st.late, (unsigned long long)st.stale, (unsigned long long)st.linkDowns, st.rttUs,
             (long long)st.offsetUs, st.clockSynced ? 1 : 0, st.pendingEvents, (unsigned long long)st.resentEvents,
             g_outDropped.load(), g_inDropped.load(), g_idleDropped.load(), (unsigned long long)g_sink.sendErr);
        if (st.clockSynced)   // own line (the one above is judged): both PeerClock levels, the inactive one a shadow (tools/clock_judge.py)
            LOGI("[Stats] clock peer=%u all=%lld low=%lld slope=%.1f ppm mode=%s\n", id, (long long)st.levelAllUs, (long long)st.levelLowUs,
                 st.slopePpm, Cfg().clockLowRtt ? "low" : "all");
    }
    {   // two-machine run 2: is a Radmin path overrun? bytes per second both ways, the biggest datagram (own line: the one above is judged)
        static uint64_t lastTx = 0, lastRx = 0, lastSent = 0, lastRxD = 0;
        LOGI("[Stats] netbytes tx=%llu B/s rx=%llu B/s txDgram=%llu/s rxDgram=%llu/s txMax=%u rxMax=%u\n",
             (unsigned long long)((g_sink.txBytes - lastTx) / 5), (unsigned long long)((g_sink.rxBytes - lastRx) / 5),
             (unsigned long long)((g_sink.sent - lastSent) / 5), (unsigned long long)((g_sink.rxDatagrams - lastRxD) / 5), g_sink.txMax, g_sink.rxMax);
        lastTx = g_sink.txBytes; lastRx = g_sink.rxBytes; lastSent = g_sink.sent; lastRxD = g_sink.rxDatagrams; g_sink.txMax = g_sink.rxMax = 0;
    }
    {
        const blob::Stats b = blob::GetStats();
        if (b.offers || b.recvBegins || b.recvBad)
            LOGI("[Stats] blob offers=%u sentBegins=%u sentChunks=%u sentEnds=%u recvBegins=%u recvChunks=%u recvComplete=%u recvBad=%u\n",
                 b.offers, b.sentBegins, b.sentChunks, b.sentEnds, b.recvBegins, b.recvChunks, b.recvComplete, b.recvBad);
    }
    if (g_session->Relay()) {   // N players (docs/v2/design/n-players.md s2): the host relays between guests
        const RelayStats& r = g_session->Relayed();
        LOGI("[Stats] net relay host=%d live=%08X fwdState=%llu fwdRecords=%llu fwdEvents=%llu held=%llu routedIn=%llu badRoute=%llu "
             "rosterTx=%llu rosterRx=%llu staleFwd=%llu unknownFwd=%llu\n", g_session->IsHost() ? 1 : 0, g_liveMask.load(),
             (unsigned long long)r.fwdStateDatagrams, (unsigned long long)r.fwdRecords, (unsigned long long)r.fwdEvents,
             (unsigned long long)r.heldEvents, (unsigned long long)r.deliveredRouted, (unsigned long long)r.badRoute,
             (unsigned long long)r.rosterTx, (unsigned long long)r.rosterRx, (unsigned long long)r.staleFwd, (unsigned long long)r.unknownFwd);
    }
}

std::atomic<void (*)(uint64_t)> g_netHook{nullptr};

// [Log] PauseProbe (2026-12-08): the World pause counter seen from this thread (the tick stops while the world is paused),
// every 100 ms, logged on change with the time since the tick last ran. Pure reads (engine/world WorldPauseCount).
void PauseProbe(uint64_t now) {
    static uint64_t s_nextUs = 0, s_tickSeenUs = 0, s_ticks = 0;
    static int s_last = -2;
    if (now < s_nextUs) return;
    s_nextUs = now + 100000;
    const uint64_t t = tick::TickCount();
    if (t != s_ticks) { s_ticks = t; s_tickSeenUs = now; }
    const unsigned long long ageMs = (unsigned long long)(s_tickSeenUs ? (now - s_tickSeenUs) / 1000 : 0);
    // Run 2 of the probe: the EngineLoop's flag bytes +0x30..+0x47 (instance *0x02ABEC00, sub_47B900; +0x32 is the
    // "engine running" byte sub_45F280 tests before UpdateWhileEngineIsPaused, +0x43 skips the loop, +0x44 gates Step)
    static uint8_t s_el[0x18]; static bool s_haveEl = false;
    uint8_t el[0x18];
    const uint32_t loop = mem::ReadOr<uint32_t>(0x02ABEC00u, 0u);
    if (loop && mem::Read((const void*)(uintptr_t)(loop + 0x30), el, sizeof(el))) {
        if (s_haveEl)
            for (int i = 0; i < (int)sizeof(el); ++i)
                if (el[i] != s_el[i]) LOGI("[Pause] engine loop +0x%02X %u -> %u, tick %llu ms ago (tick %llu)\n", 0x30 + i, s_el[i], el[i], ageMs, (unsigned long long)t);
        memcpy(s_el, el, sizeof(el)); s_haveEl = true;
    }
    // Run 3: the engine loop's pass counter (dword_4DD9688, sub_45C280) against our tick, once a second
    static uint64_t s_secUs = 0, s_secTicks = 0; static uint32_t s_secFrames = 0;
    const uint32_t fr = engine::EngineFrames();
    if (!s_secUs) { s_secUs = now; s_secTicks = t; s_secFrames = fr; }
    else if (now - s_secUs >= 1000000) {
        LOGI("[Pause] engine frames +%u ticks +%llu in %llu ms, tick %llu ms ago\n", fr - s_secFrames, (unsigned long long)(t - s_secTicks),
             (unsigned long long)((now - s_secUs) / 1000), ageMs);
        s_secUs = now; s_secTicks = t; s_secFrames = fr;
    }
    const int c = engine::WorldPauseCount();
    if (c == s_last) return;
    LOGI("[Pause] world pause count %d -> %d, tick %llu ms ago (tick %llu)\n", s_last, c, ageMs, (unsigned long long)t);
    s_last = c;
}

unsigned __stdcall NetThread(void*) {
    HANDLE waits[2] = { g_sockEvent, g_wake };
    uint8_t buf[2048];
    uint64_t lastStats = clock::NowUs();
    while (!g_stop.load()) {
        WaitForMultipleObjects(2, waits, FALSE, 5);
        WSAResetEvent(g_sockEvent);
        for (;;) {
            sockaddr_in from{}; int fl = sizeof(from);
            const int n = recvfrom(g_sock, (char*)buf, sizeof(buf), 0, (sockaddr*)&from, &fl);
            if (n == SOCKET_ERROR) break;   // WSAEWOULDBLOCK: drained (WSAECONNRESET is off, see Start)
            if (stun::LooksLikeStun(buf, (size_t)n)) { StunReceive(from, buf, (size_t)n); continue; }   // lobby host
            if (n < (int)kHeaderBytes) continue;
            Addr a; a.ip = ntohl(from.sin_addr.S_un.S_addr); a.port = ntohs(from.sin_port);
            g_sink.rxBytes += (uint64_t)n; ++g_sink.rxDatagrams; if ((uint32_t)n > g_sink.rxMax) g_sink.rxMax = (uint32_t)n;
            g_session->OnDatagram(clock::NowUs(), a, buf, (size_t)n);
        }
        StunSendPosted();
        if (g_delayedJoin && clock::NowUs() >= g_delayedJoinAtUs) { g_retarget.store(g_delayedJoin); g_delayedJoin = 0; LOGI("[Net] JoinDelayMs: joining now\n"); }
        if (const uint64_t r = g_retarget.exchange(0)) {   // lobby F8: a new host for the not-yet-joined joiner
            Addr a; a.ip = (uint32_t)(r >> 16); a.port = (uint16_t)r;
            char ipb[20];
            if (g_session->Retarget(a)) LOGI("[Lobby] joining host %s:%u\n", IpText(a.ip, ipb, sizeof(ipb)), a.port);
            else LOGW("[Lobby] join by code not applied: already joined to a host\n");
        }
        const uint64_t now = clock::NowUs();
        while (OutEvent* e = g_outEvents.Front()) {
            if (!g_session->PostEvent(e->peer, e->ev)) { /* a full window: keep it queued */ break; }
            g_outEvents.Pop();
        }
        while (OutState* s = g_outState.Front()) { g_session->SendState(now, s->body, s->n); g_outState.Pop(); }
        blob::Pump(&PostToSession, g_liveMask.load(), g_session->SelfId());
        g_session->Poll(now);
        Publish();
        LogStats(now, lastStats);
        if (Cfg().logPauseProbe) PauseProbe(now);
        if (auto hook = g_netHook.load(std::memory_order_acquire)) hook(now);
    }
    g_session->Stop(clock::NowUs());
    return 0;
}

}  // namespace

bool Start() {
    const Config& c = Cfg();
    {   // lobby-code format (docs/design/lobby-code.md): pure, every mode, logged once
        char m[160];
        if (lobbycode::SelfTest(m, sizeof(m))) LOGI("%s\n", m); else LOGE("%s\n", m);
    }
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { LOGE("[Net] WSAStartup failed\n"); return false; }
    const int slot = InstanceSlot();
    bool host;
    if (_stricmp(c.netMode, "host") == 0) host = true;
    else if (_stricmp(c.netMode, "join") == 0) host = false;
    else host = slot == 1;   // manual: the same-PC rig
    uint32_t peerIp = 0; uint16_t peerPort = (uint16_t)c.peerPort;
    JoinTarget target = JoinTarget::kPeerIp;
    // Transport=eos (docs/v2/design/eos-core.md): the session talks to eos\eos_bridge.exe on 127.0.0.1. A joiner's host
    // address is its bridge; the host's bridge sends each guest from its own loopback port to LocalPort.
    bool eos = _stricmp(c.netTransport, "eos") == 0;
    if (eos && !eosctl::Available()) {   // a manual install without the package's eos folder: the direct link still works
        LOGW("[Eos] eos\\eos_bridge.exe or eos\\eos.ini missing next to the ASI - Transport=eos falls back to udp\n");
        eos = false;
    }
    if (eos) {
        peerIp = 0x7F000001u;
        peerPort = (uint16_t)(c.eosBridgePort + (slot > 1 ? slot - 1 : 0));
        if (!host) { char t[32]; _snprintf_s(t, sizeof(t), _TRUNCATE, "%s", c.eosLobby[0] ? "the browser's lobby" : c.joinCode[0] ? c.joinCode : "EOS"); SetJoinText(t); }
    }
    else if (!host && _stricmp(c.netMode, "join") == 0) target = JoinCodeTarget(c, peerIp, peerPort);
    else if (c.joinCode[0] && !eos) LOGW("[Lobby] JoinCode ignored: [Net] Mode=%s%s (only Mode=join reads it)\n", c.netMode,
                                 host ? ", this copy hosts" : "");
    if (target == JoinTarget::kPeerIp && !host && !eos && !ParseIp(c.peerIp, peerIp)) {
        LOGE("[Net] PeerIP '%s' is not a dotted IPv4 address - co-op off\n", c.peerIp);
        return false;
    }
    if (!host && c.devJoinDelayMs > 0 && target != JoinTarget::kIdle) {   // [Dev] JoinDelayMs: a late F8 join, for rigs
        g_delayedJoin = 1ull << 48 | (uint64_t)peerIp << 16 | peerPort;
        g_delayedJoinAtUs = clock::NowUs() + (uint64_t)c.devJoinDelayMs * 1000;
        target = JoinTarget::kIdle;
        LOGI("[Net] JoinDelayMs %d: idle until then, as a late F8 join\n", c.devJoinDelayMs);
    }
    if (target == JoinTarget::kIdle) { peerIp = 0; peerPort = 0; }
    g_joinMode = !host && (_stricmp(c.netMode, "join") == 0 || eos);
    if (target == JoinTarget::kPeerIp && !host && !eos) {
        char t[32]; _snprintf_s(t, sizeof(t), _TRUNCATE, "%s:%u", c.peerIp, (unsigned)peerPort);
        SetJoinText(t);
    }

    g_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_sock == INVALID_SOCKET) { LOGE("[Net] socket() failed %d\n", WSAGetLastError()); return false; }
    // No SO_REUSEADDR: two binds of one port must fail loudly (v1 shared it and the second copy heard nothing,
    // DECISIONS.md:194-196). ICMP port-unreachable must not surface as WSAECONNRESET on the next recvfrom.
    BOOL off = FALSE; DWORD ret = 0;
    WSAIoctl(g_sock, SIO_UDP_CONNRESET, &off, sizeof(off), nullptr, 0, &ret, nullptr, nullptr);
    sockaddr_in sa{}; sa.sin_family = AF_INET;
    uint32_t bindIp = 0;
    if (c.bindIp[0] && _stricmp(c.bindIp, "any") != 0 && _stricmp(c.bindIp, "auto") != 0 && !ParseIp(c.bindIp, bindIp))
        LOGW("[Net] BindIP '%s' is not an IPv4 address - all adapters\n", c.bindIp);
    if (eos) bindIp = 0x7F000001u;   // only the local bridge talks to the game socket: no firewall prompt
    sa.sin_addr.S_un.S_addr = htonl(bindIp);
    sa.sin_port = htons(host ? (u_short)c.localPort : 0);
    if (bind(g_sock, (sockaddr*)&sa, sizeof(sa)) == SOCKET_ERROR) {
        LOGE("[Net] bind port %d failed %d (another copy hosts on it? set Mode=join) - co-op off\n",
             host ? c.localPort : 0, WSAGetLastError());
        closesocket(g_sock); g_sock = INVALID_SOCKET;
        return false;
    }
    sockaddr_in got{}; int gl = sizeof(got);
    getsockname(g_sock, (sockaddr*)&got, &gl);
    g_sockEvent = WSACreateEvent();
    WSAEventSelect(g_sock, g_sockEvent, FD_READ);   // also makes the socket non-blocking
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    g_session = new Session();
    SessionConfig sc;
    sc.host = host;
    sc.hostAddr.ip = peerIp; sc.hostAddr.port = peerPort;   // 0:0 = idle (no valid JoinCode)
    sc.players = (uint8_t)(c.players < 2 ? 2 : c.players > kMaxPlayers ? kMaxPlayers : c.players);
    if (c.players > kMaxPlayers)
        LOGW("[Net] [Coop] Players=%d: capped at %d (the ship modules keep partners' ghosts in slots 0..3)\n", c.players, kMaxPlayers);
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    sc.nonce = (uint32_t)q.QuadPart ^ (GetCurrentProcessId() << 16) ^ GetTickCount();
    if (!sc.nonce) sc.nonce = 1;
    g_session->Start(sc, &g_sink, clock::NowUs());
    g_isHost.store(host ? 1 : 0);
    g_hc.joinerClock = c.joinerClock != 0;
    PeerClock::SetLowRtt(c.clockLowRtt != 0);   // [Net] ClockLowRtt (net/peerclock.h)
    g_hc.Start(host, clock::NowUs());   // [Net] JoinerClock: a joiner's host time from 600 s
    Publish();
    char ipb[20];
    if (host) LOGI("[Net] host: mode=%s slot=%d bound port %u, up to %u players (protocol v2 proto %u)\n", c.netMode, slot,
                   ntohs(got.sin_port), sc.players, kProto);
    else if (target == JoinTarget::kIdle)
        LOGW("[Net] join: mode=%s slot=%d bound port %u, idle: no valid JoinCode, nothing is sent until F8 joins a code "
             "(protocol v2 proto %u)\n", c.netMode, slot, ntohs(got.sin_port), kProto);
    else LOGI("[Net] join: mode=%s slot=%d bound port %u -> host %s:%u%s (protocol v2 proto %u)\n", c.netMode, slot,
              ntohs(got.sin_port), IpText(peerIp, ipb, sizeof(ipb)), sc.hostAddr.port,
              target == JoinTarget::kCode ? " from JoinCode" : "", kProto);
    g_thread = (HANDLE)_beginthreadex(nullptr, 0, NetThread, nullptr, 0, nullptr);
    if (!g_thread) return false;
    if (eos) {
        eosctl::Params ep;
        ep.host = host; ep.players = sc.players; ep.gamePort = ntohs(got.sin_port); ep.bridgePort = peerPort;
        ep.name = c.serverName; ep.priv = c.netPublic == 0; ep.lobby = c.eosLobby; ep.code = c.joinCode; ep.relay = c.eosRelay; ep.redundant = c.eosRedundant; ep.jamGuard = c.eosJamGuard != 0; ep.timerOptOut = c.eosTimerOptOut != 0;
        ep.manual = _stricmp(c.netMode, "manual") == 0;
        if (!eosctl::Start(ep)) LOGE("[Net] Transport=eos: the bridge is not running - no partner can reach this copy\n");
        lobbyui::Start(host);
    } else if (host && _stricmp(c.netMode, "host") == 0) {   // lobby host mode: UPnP + STUN + the codes, on their own thread
        char m[160];
        if (stun::SelfTest(m, sizeof(m))) LOGI("%s\n", m); else LOGE("%s\n", m);
        lobby::StartHost(ntohs(got.sin_port));
        lobbyui::Start(true);
    } else if (g_joinMode) {
        lobbyui::Start(false);
    }
    return true;
}

void Stop() {
    lobbyui::Stop();
    eosctl::Stop();
    lobby::Stop();    // first: it may still remove the UPnP mapping (bounded wait)
    if (!g_thread) return;
    g_stop.store(1); SetEvent(g_wake);
    WaitForSingleObject(g_thread, 500);
}

bool     IsHost() { return g_isHost.load() != 0; }
uint8_t  SelfId() { return (uint8_t)g_self.load(); }
bool     PeerLive(uint8_t peer) { return peer < 32 && (g_liveMask.load() >> peer & 1u); }
int      LivePeers() { uint32_t m = g_liveMask.load(); int n = 0; while (m) { n += m & 1; m >>= 1; } return n; }
bool     HostClockSynced() { return g_synced.load() != 0; }

uint64_t HostNowUs() { return g_hc.Now(clock::NowUs()); }   // never runs back (hostclock.h)
uint64_t HostAtLocal(uint64_t localUs) { return HostNowUs() - (clock::NowUs() - localUs); }

// The out rings are single-producer. Audit 2026-12-08: sync/travel posts from its detour on the thread it last saw run the
// tick, which in tick fallback can run beside the new tick thread; a short spin makes every caller one producer.
SpinLock g_outLock;

bool PostEvent(uint8_t peer, const Event& e) {
    {
        SpinGuard g(g_outLock);
        OutEvent* s = g_outEvents.Reserve();
        if (!s) { g_outDropped.fetch_add(1); return false; }
        s->peer = peer; s->ev = e; g_outEvents.Commit();
    }
    SetEvent(g_wake);
    return true;
}

bool SendState(const uint8_t* body, size_t n) {
    if (n > sizeof(OutState::body)) return false;
    SpinGuard g(g_outLock);
    OutState* s = g_outState.Reserve();
    if (!s) { g_outDropped.fetch_add(1); return false; }
    s->n = (uint16_t)n; memcpy(s->body, body, n); g_outState.Commit();
    SetEvent(g_wake);
    return true;
}

bool StunPost(uint32_t serverIp, uint16_t serverPort, const uint8_t tid[12]) {
    if (g_sock == INVALID_SOCKET || !g_thread || g_stop.load()) return false;
    AcquireSRWLockExclusive(&g_stunLock);
    g_stun.state = kStunPosted; g_stun.srvIp = serverIp; g_stun.srvPort = serverPort; memcpy(g_stun.tid, tid, 12);
    ReleaseSRWLockExclusive(&g_stunLock);
    g_stunPosted.store(1);
    SetEvent(g_wake);
    return true;
}

bool StunAnswer(uint32_t* ip, uint16_t* port) {
    AcquireSRWLockExclusive(&g_stunLock);
    const bool done = g_stun.state == kStunDone;
    if (done) { *ip = g_stun.ip; *port = g_stun.port; g_stun.state = kStunIdle; }
    ReleaseSRWLockExclusive(&g_stunLock);
    return done;
}

void StunCancel() {
    AcquireSRWLockExclusive(&g_stunLock);
    g_stun.state = kStunIdle;
    ReleaseSRWLockExclusive(&g_stunLock);
}

bool JoinByCode(const char* text, char* err, size_t errN) {
    char why[160] = {};
    auto fail = [&](const char* w) { if (err && errN) strncpy_s(err, errN, w, _TRUNCATE); return false; };
    if (!g_thread) return fail("the network link is off");
    if (!g_joinMode) return fail("joining by code needs [Net] Mode=join in AC4Coop.ini");
    if (g_self.load() != kNoPeer) return fail("already connected to a host");
    if (eosctl::Active()) {   // Transport=eos: a 6-character lobby code; the bridge restarts as join --code
        char code[8];
        if (!text || !eosctl::ValidCode(text, code)) return fail("not a 6-character EOS code (the host's title shows it; F7 copies it)");
        SetJoinText(code);
        return eosctl::JoinCode(code) ? true : fail("the bridge is not running");
    }
    uint32_t ip = 0; uint16_t port = 0; char canon[lobbycode::kTextBytes];
    if (!text || !CodeToHost(text, ip, port, canon, why, sizeof(why))) return fail(why[0] ? why : "no text");
    SetJoinText(canon);
    g_retarget.store(1ull << 48 | (uint64_t)ip << 16 | port);
    SetEvent(g_wake);
    char ipb[20];
    LOGI("[Lobby] join by code %s -> host %s:%u\n", canon, IpText(ip, ipb, sizeof(ipb)), port);
    return true;
}


void JoinTargetText(char* out, size_t n) {
    AcquireSRWLockShared(&g_joinLock);
    strncpy_s(out, n, g_joinText, _TRUNCATE);
    ReleaseSRWLockShared(&g_joinLock);
}

void SetNetThreadHook(void (*fn)(uint64_t)) { g_netHook.store(fn, std::memory_order_release); }
void OnRecordKind(uint8_t kind, RecordFn fn) { g_recordFn[kind] = fn; }
void OnEventType(uint16_t type, EventFn fn) { if (type < 64) g_eventFn[type] = fn; }

void TickDrain() {
    g_lastDrainUs.store(clock::NowUs(), std::memory_order_relaxed);
    while (InEvent* e = g_inEvents.Front()) {
        const EventFn fn = e->ev.type < 64 ? g_eventFn[e->ev.type] : nullptr;
        if (fn) fn(*e); else g_unhandled.fetch_add(1);
        g_inEvents.Pop();
    }
    while (InRecord* r = g_inRecords.Front()) {
        const RecordFn fn = g_recordFn[r->rec.kind];
        if (fn) fn(*r); else g_unhandled.fetch_add(1);
        g_inRecords.Pop();
    }
}

}  // namespace v2::net

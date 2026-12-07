// sync/savefollow (savefollow.h): the guest's save follows the host's. Runs on the game's save thread (engine/savegame
// handlers) and the net thread (net/blob); no tick needed, so it works at the title menu.
#include "savefollow.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/paths.h"
#include "../engine/savegame.h"
#include "../net/blob.h"
#include "../net/net.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <vector>

namespace v2::savefollow {
namespace {

namespace sg = engine::savegame;
constexpr uint8_t kChan = net::blob::kChanSave;
constexpr int     kWaitMs = 10000;
constexpr int     kBackupKeys = 16;

volatile LONG g_backedUp[kBackupKeys] = {};   // per key 0..15: the guest's own bytes kept once this session
volatile LONG g_lines = 0;
bool Line() { return InterlockedIncrement(&g_lines) <= 400; }

void Backup(int key, const uint8_t* p, uint32_t n, const char* why) {
    if (key < 0 || !p || !n) return;
    if (key < kBackupKeys && InterlockedExchange(&g_backedUp[key], 1) != 0) return;
    char dir[MAX_PATH], path[MAX_PATH];
    _snprintf_s(dir, sizeof(dir), _TRUNCATE, "%s\\AC4Coop_save_backup", Paths::ModuleDir());
    CreateDirectoryA(dir, nullptr);
    SYSTEMTIME t; GetLocalTime(&t);
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\key%d_%04u%02u%02u-%02u%02u%02u_pid%lu_%s.bin", dir, key, t.wYear, t.wMonth, t.wDay,
                t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId(), why);
    FILE* f = nullptr;
    const bool ok = fopen_s(&f, path, "wb") == 0 && f && fwrite(p, 1, n, f) == n;
    if (f) fclose(f);
    LOGI("[Save] backup of our own key %d (%u bytes, crc %08X) %s: %s\n", key, n, net::blob::Crc32(p, n), ok ? "written" : "FAILED", path);
}

// SV1 (2026-12-07): the game reads every slot (keys 0..9) once, ~3 s after start on its save thread, and loads from
// that copy later (no read on Continue). So the guest's first read of a game slot waits for the host's save (the player
// joins at the title, F8) for up to [Coop] SaveFollowWaitSec; later reads do not wait again.
volatile LONG g_waited = 0;
void WaitForHost(int key) {
    const int sec = Cfg().saveFollowWaitSec;
    if (sec <= 0 || InterlockedExchange(&g_waited, 1) != 0) return;
    net::blob::Got g;
    if (net::blob::Latest(kChan, g)) return;
    LOGI("[Save] guest read key %d: waiting up to %d s for the host's save (join the host now: F8 with its code)\n", key, sec);
    const DWORD t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < sec * 1000 && !net::blob::Latest(kChan, g)) Sleep(100);
    const bool got = net::blob::Latest(kChan, g);
    LOGI("[Save] guest read key %d: wait ended after %lu ms: %s (live peers %d)\n", key, GetTickCount() - t0,
         got ? "the host's save is here" : "no host save, our own kept", net::LivePeers());
}

// The host's newest bytes; waits for a transfer in progress (the guest's read can come right after the join).
bool HostBytes(std::vector<uint8_t>& out, net::blob::Got& g, const char* what, int key) {
    if (net::blob::Receiving(kChan)) {
        LOGI("[Save] guest %s key %d: the host's save is arriving, waiting up to %d ms\n", what, key, kWaitMs);
        for (int t = 0; t < kWaitMs && net::blob::Receiving(kChan); t += 50) Sleep(50);
    }
    return net::blob::CopyLatest(kChan, out, g);
}

void Offer(int key, const uint8_t* p, uint32_t n, const char* what) {
    const uint32_t v = net::blob::Offer(kChan, p, n, (uint32_t)key);
    if (Line()) LOGI("[Save] host offers key %d from its %s: %u bytes crc %08X version %u, live peers %d\n", key, what, n,
                     net::blob::Crc32(p, n), v, net::LivePeers());
}

void AfterRead(int key, bool ok, sg::Vec* v, bool* okOut) {
    const uint32_t n = (ok && v) ? v->size : 0;
    const uint8_t* p = (ok && v) ? v->ptr : nullptr;
    const bool host = net::IsHost();
    if (Line()) LOGI("[Save] read key %d ok %d size %u crc %08X thread %lu role %s\n", key, ok ? 1 : 0, n, (p && n) ? net::blob::Crc32(p, n) : 0u,
                     GetCurrentThreadId(), host ? "host" : "guest");
    if (key < 0) return;
    if (host) { if (p && n) Offer(key, p, n, "read"); return; }
    WaitForHost(key);
    std::vector<uint8_t> hb; net::blob::Got g;
    if (!HostBytes(hb, g, "read", key)) { if (Line()) LOGI("[Save] guest read key %d: no host save yet, our own kept\n", key); return; }
    // SV1: substituting every slot made the host's save appear in 8 empty slots. Only the host's own slot follows.
    if ((int)g.tag != key) { if (Line()) LOGI("[Save] guest read key %d: not the host's slot (%d), our own kept\n", key, (int)g.tag); return; }
    if (p && n && n == hb.size() && net::blob::Crc32(p, n) == g.crc) {
        if (Line()) LOGI("[Save] guest read key %d: already the host's save (version %u crc %08X)\n", key, g.version, g.crc);
        return;
    }
    Backup(key, p, n, "read");
    const bool done = sg::Replace(v, hb.data(), (uint32_t)hb.size());
    if (done) *okOut = true;
    LOGI("[Save] guest read key %d: host's save %s (host key %d version %u size %u crc %08X; ours ok %d size %u)\n", key,
         done ? "substituted" : "NOT substituted (vector)", (int)g.tag, g.version, g.size, g.crc, ok ? 1 : 0, n);
}

bool BeforeWrite(int key, const uint8_t* src, uint32_t size, std::vector<uint8_t>& subst) {
    if (key < 0 || net::IsHost()) return false;
    net::blob::Got g;
    if (!HostBytes(subst, g, "write", key)) { if (Line()) LOGI("[Save] guest write key %d: no host save yet, our own written\n", key); return false; }
    if ((int)g.tag != key) { if (Line()) LOGI("[Save] guest write key %d: not the host's slot (%d), our own written\n", key, (int)g.tag); return false; }
    if (size == subst.size() && net::blob::Crc32(src, size) == g.crc) return false;   // the same bytes
    Backup(key, src, size, "write");
    LOGI("[Save] guest write key %d: host's save written instead (host key %d version %u size %u crc %08X; ours size %u crc %08X)\n", key,
         (int)g.tag, g.version, g.size, g.crc, size, net::blob::Crc32(src, size));
    return true;
}

void AfterWrite(int key, const uint8_t* src, uint32_t size, bool ok) {
    const bool host = net::IsHost();
    if (Line()) LOGI("[Save] write key %d ok %d size %u crc %08X thread %lu role %s\n", key, ok ? 1 : 0, size, net::blob::Crc32(src, size),
                     GetCurrentThreadId(), host ? "host" : "guest");
    if (host && ok && key >= 0) Offer(key, src, size, "write");
}

}  // namespace

void Init() {
    if (!Cfg().saveFollow) return;
    sg::Handlers h; h.afterRead = &AfterRead; h.beforeWrite = &BeforeWrite; h.afterWrite = &AfterWrite;
    const bool ok = sg::Install(h);
    LOGI("[Save] save follow %s (hooks 0x005180E0 write, 0x005183C0 read; init thread %lu): host offers its game save, a guest "
         "loads and writes the host's\n", ok ? "on" : "NOT on: a hook was refused", GetCurrentThreadId());
}

}  // namespace v2::savefollow

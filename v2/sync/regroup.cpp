// sync/regroup (regroup.h).
#include <windows.h>

#include "regroup.h"
#include "avatar.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/HookMath.h"
#include "../engine/npc.h"
#include "../engine/world.h"
#include "../net/net.h"

#include <atomic>
#include <cmath>

namespace v2::regroup {
namespace {

constexpr int      kGroundCtx = 4;                  // AIActor::GetCurrentContextID(1) on the ground (engine/avatar.h)
constexpr float    kSideM = 1.2f, kProbeUpM = 0.9f, kProbeHalfM = 1.5f, kFloorTolM = 1.0f, kMaxM = 2000.0f;
constexpr uint64_t kCooldownUs = 2000000, kStatsUs = 5000000;

bool     g_down = false, g_on = false;
std::atomic<int> g_testReq{0};
uint64_t g_lastUs = 0, g_lastStatsUs = 0;
uint32_t s_press = 0, s_done = 0, s_refused = 0;

bool GameHasFocus() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

void Refuse(const char* why, int a = 0) {
    ++s_refused;
    LOGI("[Regroup] refused: %s (%d) host %llu us\n", why, a, (unsigned long long)net::HostNowUs());
}

void Go() {
    ++s_press;
    void* me = engine::LocalPlayerEntity();
    float mine[3] = {};
    if (!me || !engine::npc::Position(me, mine)) return Refuse("no player");
    if (const int c = avatar::LocalContext(); c != kGroundCtx) return Refuse("you are not on the ground, context", c);
    float p[3] = {}, f[2] = {};
    int ctx = 0; bool aboard = false; int peer = -1;
    for (int id = 0; id < net::kMaxPeers && peer < 0; ++id)
        if (id != net::SelfId() && net::PeerLive((uint8_t)id) && avatar::PeerStand((unsigned char)id, p, f, &ctx, &aboard)) peer = id;
    if (peer < 0) return Refuse("the partner has no body in this world");
    if (ctx != kGroundCtx) return Refuse("the partner is not on the ground, context", ctx);
    if (aboard) return Refuse("the partner is aboard its ship", peer);
    const float dist = hypotf(p[0] - mine[0], p[1] - mine[1]);
    if (dist > kMaxM) return Refuse("the partner is too far, m", (int)dist);
    float fl = hypotf(f[0], f[1]);
    float fx = 1.0f, fy = 0.0f;
    if (fl > 0.1f) { fx = f[0] / fl; fy = f[1] / fl; }
    const float cand[4][2] = { { p[0] - fx * kSideM, p[1] - fy * kSideM },   // behind
                               { p[0] + fy * kSideM, p[1] - fx * kSideM },   // one side (matrix row 0)
                               { p[0] - fy * kSideM, p[1] + fx * kSideM },   // the other
                               { p[0], p[1] } };                             // its own spot
    int pick = -1; float z = 0.0f;
    for (int i = 0; i < 4 && pick < 0; ++i) {
        float g = 0.0f;
        if (engine::GroundZ(cand[i][0], cand[i][1], p[2] + kProbeUpM, kProbeHalfM, &g) && fabsf(g - p[2]) <= kFloorTolM) { pick = i; z = g; }
    }
    if (pick < 0) return Refuse("no loaded ground beside the partner here, m", (int)dist);
    // the pilot's teleport frame (dev/pilot.cpp, foot_rig's held teleports): row 1 the facing, row 0 = (fy, -fx), row 2 up
    HookMath::Transform m;
    m.M11 = fy;  m.M12 = -fx; m.M13 = 0.0f; m.M14 = 0.0f;
    m.M21 = fx;  m.M22 = fy;  m.M23 = 0.0f; m.M24 = 0.0f;
    m.M31 = 0.0f; m.M32 = 0.0f; m.M33 = 1.0f; m.M34 = 0.0f;
    m.M41 = cand[pick][0]; m.M42 = cand[pick][1]; m.M43 = z + 0.05f; m.M44 = 1.0f;
    engine::npc::Drive(me, m, true);
    float after[3] = {};
    engine::npc::Position(me, after);
    ++s_done;
    LOGI("[Regroup] moved to peer %d: from (%.2f, %.2f, %.2f) to (%.2f, %.2f, %.2f) spot %d ground %.2f (read %.2f, %.2f, %.2f), "
         "partner at (%.2f, %.2f, %.2f) %.1f m away host %llu us\n", peer, mine[0], mine[1], mine[2], m.M41, m.M42, m.M43, pick, z,
         after[0], after[1], after[2], p[0], p[1], p[2], dist, (unsigned long long)net::HostNowUs());
}

void Tick(void*, uint64_t nowUs) {
    const int key = Cfg().regroupKey;
    const bool down = key > 0 && key < 256 && GameHasFocus() && (GetAsyncKeyState(key) & 0x8000) != 0;
    const bool edge = down && !g_down;
    g_down = down;
    if (edge && (!g_lastUs || nowUs - g_lastUs >= kCooldownUs)) { g_lastUs = nowUs; Go(); }
    else if (g_testReq.exchange(0, std::memory_order_acq_rel)) { LOGI("[Regroup] test press (pilot)\n"); g_lastUs = nowUs; Go(); }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        float me[3] = {};
        const bool have = avatar::LocalPos(me);
        LOGI("[Stats] regroup press=%u done=%u refused=%u ctx=%d self=(%.2f, %.2f, %.2f) have=%d host %llu us\n", s_press, s_done,
             s_refused, avatar::LocalContext(), me[0], me[1], me[2], have ? 1 : 0, (unsigned long long)net::HostNowUs());
    }
}

}  // namespace

void Init() {
    if (Cfg().regroupKey <= 0) return;
    tick::Register("regroup", 305, &Tick);   // after avatar (300): this tick's capture and samples
    g_on = true;
    LOGI("[Regroup] on: key %d (on foot: go to the partner's side)\n", Cfg().regroupKey);
}

bool TestPress() {
    if (!g_on) return false;
    g_testReq.store(1, std::memory_order_release);
    return true;
}

}  // namespace v2::regroup

// sync/regroup (regroup.h).
#include <windows.h>

#include "regroup.h"
#include "avatar.h"
#include "peership.h"
#include "travel.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../sdk/math.h"
#include "../sdk/drive.h"
#include "../sdk/entity.h"
#include "../sdk/naval.h"
#include "../sdk/world.h"
#include "../net/net.h"

#include <atomic>
#include <cmath>

namespace v2::regroup {
namespace {

constexpr int      kGroundCtx = 4;                  // AIActor::GetCurrentContextID(1) on the ground (engine/avatar.h)
constexpr float    kSideM = 1.2f, kProbeUpM = 0.9f, kProbeHalfM = 1.5f, kFloorTolM = 1.0f, kMaxM = 2000.0f;
constexpr uint64_t kCooldownUs = 2000000, kStatsUs = 5000000;
constexpr float    kShipSideM = 80.0f, kShipNearM = 150.0f;   // sea mode: 80 m off the partner's ghost; refused within 150 m

bool     g_down = false, g_on = false;
int      g_lastPeer = -1;   // N players (n-players.md s3): the partner the last press went to; the next press tries the next
std::atomic<int> g_testReq{0};
uint64_t g_lastUs = 0, g_lastStatsUs = 0;
uint32_t s_press = 0, s_done = 0, s_refused = 0, s_shipDone = 0;
// [Coop] TravelSpread: after a travel both Jackdaws arrive on the same naval point, hull in hull (live s7-s9: crew dragged
// off, floating). The guest moves its own ship kShipSideM off the partner's ghost once per world, if within kSpreadM.
constexpr float    kSpreadM = 45.0f;
constexpr uint64_t kSpreadWindowUs = 40000000;
uint32_t g_spreadGen = 0, s_spreads = 0; uint64_t g_spreadUntilUs = 0; bool g_spreadDone = false;
// [Coop] TravelSpreadStepCm (default 0 = the one-frame 80 m jump above). Our crew ride our Jackdaw through the engine's
// physics carry (docs/v2/re/ship-crew.md F2): a physics write of the hull reaches each crew CharacterController through
// sub_74EF20 -> CC vt+0x134 0x7B34C0, which adds the whole hull jump to CC+0xB0 (extra displacement), and the CC update
// sub_7C97F0 turns it into velocity: CC+0xA0 += CC+0xB0 * (*(CC+8)+0x5C)+0x8A4 (IDA 2026-12-14). One 80 m jump is one
// CC step at 80 m x that factor (2400 m/s if it is 1/dt at 30 fps; the factor's meaning is UNVERIFIED), swept from inside
// the partner's hull (we spread only when within 45 m of it); whether the sweep collides is UNVERIFIED. With a step, the
// remaining offset is added to our ship's own current matrix (the sim's latest pose, so no second writer fights it) at
// most StepCm a frame, so each carry delta stays near sailing size (0.5 m/frame = 15 m/s at 30 fps).
float    g_spRem = 0.0f, g_spUx = 0.0f, g_spUy = 0.0f; uint32_t g_spRemGen = 0; uint64_t g_spRemUntilUs = 0; uint32_t s_spreadSteps = 0;
constexpr uint64_t kSpreadStepMaxUs = 15000000;

void SpreadStep(uint64_t nowUs) {
    if (g_spRem <= 0.0f) return;
    void* mine = sdk::naval::ship::PlayerShip();
    HookMath::Transform cur;
    if (tick::WorldGen() != g_spRemGen || nowUs > g_spRemUntilUs || !mine || !sdk::naval::ship::EntityMatrix(mine, &cur)) {
        LOGI("[Regroup] travel spread steps stopped: %.1f m left (world %d, time %d, ship %d) host %llu us\n", g_spRem,
             tick::WorldGen() != g_spRemGen ? 1 : 0, nowUs > g_spRemUntilUs ? 1 : 0, mine ? 1 : 0, (unsigned long long)net::HostNowUs());
        g_spRem = 0.0f; return;
    }
    const float st = fminf(g_spRem, (float)Cfg().travelSpreadStepCm * 0.01f);
    cur.M41 += g_spUx * st; cur.M42 += g_spUy * st;
    sdk::naval::ship::Drive(mine, cur, true);
    g_spRem -= st; ++s_spreadSteps;
    if (g_spRem <= 0.0f) {
        g_spRem = 0.0f;
        LOGI("[Regroup] travel spread steps done: %u steps, ship at (%.2f, %.2f) host %llu us\n", s_spreadSteps, cur.M41, cur.M42, (unsigned long long)net::HostNowUs());
    }
}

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

// At sea: we hold our Jackdaw's wheel (CaptainAtWheel 1 on its GcLShip).
void* AtHelm() {
    void* s = sdk::naval::ship::PlayerShip();
    void* gcl = s ? sdk::naval::ship::Logic(s) : nullptr;
    return gcl && sdk::naval::ship::CaptainAtWheel(gcl) == 1 ? s : nullptr;
}

void* FirstGhost(int* peerOut) {
    for (int id = 0; id < net::kMaxPeers; ++id)
        if (id != net::SelfId() && net::PeerLive((uint8_t)id))
            if (void* g = peership::GhostEntity((unsigned char)id)) { *peerOut = id; return g; }
    return nullptr;
}

// N players: the live partners in turn, starting after the one the last press went to (it comes last), the first that
// `ok` accepts. Two players: always the one partner, as before.
template <class F> int NextPartner(F ok) {
    for (int k = 1; k <= net::kMaxPeers; ++k) {
        const int id = (g_lastPeer + k + net::kMaxPeers) % net::kMaxPeers;
        if (id != net::SelfId() && net::PeerLive((uint8_t)id) && ok(id)) return id;
    }
    return -1;
}

// Our Jackdaw goes kShipSideM off the partner's ghost's side (its matrix row 0), with the ghost's rotation and our own
// height (Entity::SetGlobalMatrixInternal with physics, engine/ship Drive, as the AI-ship drive writes hulls).
void GoShip(void* mine) {
    void* ghost = nullptr;
    const int peer = NextPartner([&](int id) { return (ghost = peership::GhostEntity((unsigned char)id)) != nullptr; });
    if (peer < 0 || !ghost) return Refuse("the partner's ship is not here (no ghost)");
    g_lastPeer = peer;
    HookMath::Transform gm, om;
    if (!sdk::naval::ship::EntityMatrix(ghost, &gm) || !sdk::naval::ship::EntityMatrix(mine, &om)) return Refuse("no ship matrix");
    const float dist = hypotf(gm.M41 - om.M41, gm.M42 - om.M42);
    if (dist < kShipNearM) return Refuse("already beside the partner's ship, m", (int)dist);
    float rx = gm.M11, ry = gm.M12;
    const float rl = hypotf(rx, ry);
    if (rl < 0.1f) return Refuse("the partner's ship has no heading");
    rx /= rl; ry /= rl;
    HookMath::Transform m = gm;
    m.M41 = gm.M41 + rx * kShipSideM; m.M42 = gm.M42 + ry * kShipSideM; m.M43 = om.M43; m.M44 = 1.0f;
    sdk::naval::ship::Drive(mine, m, true);
    HookMath::Transform after;
    sdk::naval::ship::EntityMatrix(mine, &after);
    ++s_done; ++s_shipDone;
    LOGI("[Regroup] ship moved beside peer %d: from (%.2f, %.2f, %.2f) to (%.2f, %.2f, %.2f) (read %.2f, %.2f, %.2f), its ship at "
         "(%.2f, %.2f, %.2f) %.1f m away host %llu us\n", peer, om.M41, om.M42, om.M43, m.M41, m.M42, m.M43, after.M41, after.M42,
         after.M43, gm.M41, gm.M42, gm.M43, dist, (unsigned long long)net::HostNowUs());
}

void Spread(uint64_t nowUs) {
    const uint32_t gen = tick::WorldGen();
    if (gen != g_spreadGen) { g_spreadGen = gen; g_spreadUntilUs = nowUs + kSpreadWindowUs; g_spreadDone = false; }
    if (g_spreadDone || nowUs > g_spreadUntilUs) return;
    void* mine = AtHelm();   // the travel puts us at the wheel; S-regroup-sea: a move at the wheel keeps wheel and player
    int peer = -1;
    void* ghost = mine ? FirstGhost(&peer) : nullptr;
    if (!ghost) return;
    HookMath::Transform gm, om;
    if (!sdk::naval::ship::EntityMatrix(ghost, &gm) || !sdk::naval::ship::EntityMatrix(mine, &om)) return;
    const float dist = hypotf(gm.M41 - om.M41, gm.M42 - om.M42);
    g_spreadDone = true;   // one look per world: a ghost seen apart is never chased later
    if (dist >= kSpreadM) { LOGI("[Regroup] travel spread not needed: peer %d's ship %.1f m away host %llu us\n", peer, dist, (unsigned long long)net::HostNowUs()); return; }
    float rx = gm.M11, ry = gm.M12;
    const float rl = hypotf(rx, ry);
    if (rl < 0.1f) return;
    rx /= rl; ry /= rl;
    HookMath::Transform m = om;   // our own rotation and height, moved beside the ghost
    m.M41 = gm.M41 + rx * kShipSideM; m.M42 = gm.M42 + ry * kShipSideM;
    if (Cfg().travelSpreadStepCm > 0) {   // [Coop] TravelSpreadStepCm: the same target offset, a bit each frame (SpreadStep)
        const float dx = m.M41 - om.M41, dy = m.M42 - om.M42, dl = hypotf(dx, dy);
        if (dl > 0.01f) { g_spUx = dx / dl; g_spUy = dy / dl; g_spRem = dl; g_spRemGen = tick::WorldGen(); g_spRemUntilUs = nowUs + kSpreadStepMaxUs; s_spreadSteps = 0; }
        ++s_spreads;
        LOGI("[Regroup] travel spread: our ship was %.1f m from peer %d's, moving %.1f m in steps of %d cm toward (%.2f, %.2f) host %llu us\n",
             dist, peer, dl, Cfg().travelSpreadStepCm, m.M41, m.M42, (unsigned long long)net::HostNowUs());
        return;
    }
    sdk::naval::ship::Drive(mine, m, true);
    HookMath::Transform after;
    sdk::naval::ship::EntityMatrix(mine, &after);
    ++s_spreads;
    LOGI("[Regroup] travel spread: our ship was %.1f m from peer %d's, moved from (%.2f, %.2f) to (%.2f, %.2f) (read %.2f, %.2f) host %llu us\n",
         dist, peer, om.M41, om.M42, m.M41, m.M42, after.M41, after.M42, (unsigned long long)net::HostNowUs());
}

void Go() {
    ++s_press;
    // [Coop] TravelFollow >= 1 and the partner in another world: the regroup is a fast travel to it (sync/travel)
    if (travel::PartnerElsewhere()) {
        if (!travel::GoToPartner("regroup")) return Refuse("the partner is in another world and no fast travel there is allowed or known");
        ++s_done;
        LOGI("[Regroup] the partner is in another world: fast travel there host %llu us\n", (unsigned long long)net::HostNowUs());
        return;
    }
    if (void* ship = AtHelm()) return GoShip(ship);   // at our wheel: the ship goes (2026-12-01, sea mode)
    void* me = sdk::world::LocalPlayerEntity();
    float mine[3] = {};
    if (!me || !sdk::entity::Position(me, mine)) return Refuse("no player");
    if (const int c = avatar::LocalContext(); c != kGroundCtx) return Refuse("you are not on the ground, context", c);
    float p[3] = {}, f[2] = {};
    int ctx = 0; bool aboard = false;
    const int peer = NextPartner([&](int id) { return avatar::PeerStand((unsigned char)id, p, f, &ctx, &aboard); });
    if (peer < 0) return Refuse("the partner has no body in this world");
    g_lastPeer = peer;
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
        if (sdk::world::GroundZ(cand[i][0], cand[i][1], p[2] + kProbeUpM, kProbeHalfM, &g) && fabsf(g - p[2]) <= kFloorTolM) { pick = i; z = g; }
    }
    if (pick < 0) return Refuse("no loaded ground beside the partner here, m", (int)dist);
    // the pilot's teleport frame (dev/pilot.cpp, foot_rig's held teleports): row 1 the facing, row 0 = (fy, -fx), row 2 up
    HookMath::Transform m;
    m.M11 = fy;  m.M12 = -fx; m.M13 = 0.0f; m.M14 = 0.0f;
    m.M21 = fx;  m.M22 = fy;  m.M23 = 0.0f; m.M24 = 0.0f;
    m.M31 = 0.0f; m.M32 = 0.0f; m.M33 = 1.0f; m.M34 = 0.0f;
    m.M41 = cand[pick][0]; m.M42 = cand[pick][1]; m.M43 = z + 0.05f; m.M44 = 1.0f;
    sdk::drive::Drive(me, m, true);
    float after[3] = {};
    sdk::entity::Position(me, after);
    ++s_done;
    LOGI("[Regroup] moved to peer %d: from (%.2f, %.2f, %.2f) to (%.2f, %.2f, %.2f) spot %d ground %.2f (read %.2f, %.2f, %.2f), "
         "partner at (%.2f, %.2f, %.2f) %.1f m away host %llu us\n", peer, mine[0], mine[1], mine[2], m.M41, m.M42, m.M43, pick, z,
         after[0], after[1], after[2], p[0], p[1], p[2], dist, (unsigned long long)net::HostNowUs());
}

void Tick(void*, uint64_t nowUs) {
    if (Cfg().travelSpread && !net::IsHost()) { SpreadStep(nowUs); Spread(nowUs); }
    const int key = Cfg().regroupKey;
    const bool down = key > 0 && key < 256 && GameHasFocus() && (GetAsyncKeyState(key) & 0x8000) != 0;
    const bool edge = down && !g_down;
    g_down = down;
    if (edge && (!g_lastUs || nowUs - g_lastUs >= kCooldownUs)) { g_lastUs = nowUs; Go(); }
    else if (const int req = g_testReq.exchange(0, std::memory_order_acq_rel)) {
        LOGI(req == 2 ? "[Regroup] press after the travel (sync/travel)\n" : "[Regroup] test press (pilot)\n");
        g_lastUs = nowUs; Go();
    }
    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        float me[3] = {};
        const bool have = avatar::LocalPos(me);
        LOGI("[Stats] regroup press=%u done=%u refused=%u ctx=%d self=(%.2f, %.2f, %.2f) have=%d host %llu us\n", s_press, s_done,
             s_refused, avatar::LocalContext(), me[0], me[1], me[2], have ? 1 : 0, (unsigned long long)net::HostNowUs());
        if (void* ship = sdk::naval::ship::PlayerShip()) {   // sea mode: our ship, our wheel, the partner's ghost (S-regroup-sea)
            HookMath::Transform om, gm;
            int peer = -1;
            void* ghost = FirstGhost(&peer);
            void* gcl = sdk::naval::ship::Logic(ship);
            const bool haveO = sdk::naval::ship::EntityMatrix(ship, &om), haveG = ghost && sdk::naval::ship::EntityMatrix(ghost, &gm);
            LOGI("[Stats] regroupsea shipDone=%u spreads=%u captain=%d ship=(%.2f, %.2f, %.2f) ghost=(%.2f, %.2f, %.2f) haveGhost=%d dist=%.1f host %llu us\n",
                 s_shipDone, s_spreads, gcl ? sdk::naval::ship::CaptainAtWheel(gcl) : -1, haveO ? om.M41 : 0.0f, haveO ? om.M42 : 0.0f, haveO ? om.M43 : 0.0f,
                 haveG ? gm.M41 : 0.0f, haveG ? gm.M42 : 0.0f, haveG ? gm.M43 : 0.0f, haveG ? 1 : 0,
                 haveO && haveG ? hypotf(gm.M41 - om.M41, gm.M42 - om.M42) : -1.0f, (unsigned long long)net::HostNowUs());
        }
    }
}

}  // namespace

void Init() {
    if (Cfg().regroupKey <= 0 && !Cfg().travelSpread) return;
    tick::Register("regroup", 305, &Tick);   // after avatar (300): this tick's capture and samples
    g_on = true;
    LOGI("[Regroup] on: key %d (on foot: go to the partner's side)\n", Cfg().regroupKey);
}

bool PressAfterTravel() {
    if (!g_on) return false;
    g_testReq.store(2, std::memory_order_release);
    return true;
}

bool TestPress() {
    if (!g_on) return false;
    g_testReq.store(1, std::memory_order_release);
    return true;
}

}  // namespace v2::regroup

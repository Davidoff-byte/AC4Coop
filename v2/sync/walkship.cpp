// sync/walkship (walkship.h).
#include "walkship.h"
#include "peership.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../sdk/math.h"
#include "../sdk/drive.h"
#include "../sdk/naval.h"
#include "../sdk/world.h"
#include "../net/net.h"

#include <cmath>
#include <cstring>

namespace v2::walkship {
namespace {

constexpr uint64_t kPosUs = 500000, kStatsUs = 5000000;
constexpr float    kNearM = 60.0f;

// Row-vector frames (world = local x R + t), the convention sync/peership and the ghost drive use.
struct Frame { float R[3][3]; float t[3]; };
bool FrameOf(void* ent, Frame& f) {
    HookMath::Transform m;
    if (!sdk::naval::ship::EntityMatrix(ent, &m)) return false;
    f.R[0][0] = m.M11; f.R[0][1] = m.M12; f.R[0][2] = m.M13;
    f.R[1][0] = m.M21; f.R[1][1] = m.M22; f.R[1][2] = m.M23;
    f.R[2][0] = m.M31; f.R[2][1] = m.M32; f.R[2][2] = m.M33;
    f.t[0] = m.M41; f.t[1] = m.M42; f.t[2] = m.M43;
    return true;
}
void ToLocal(const Frame& f, const float p[3], float l[3]) {
    const float d[3] = { p[0] - f.t[0], p[1] - f.t[1], p[2] - f.t[2] };
    for (int j = 0; j < 3; ++j) l[j] = d[0] * f.R[j][0] + d[1] * f.R[j][1] + d[2] * f.R[j][2];
}
void ToWorld(const Frame& f, const float l[3], float p[3]) {
    for (int k = 0; k < 3; ++k) p[k] = f.t[k] + l[0] * f.R[0][k] + l[1] * f.R[1][k] + l[2] * f.R[2][k];
}

bool     g_on = false;
int      g_ride = -1;                 // the peer whose ghost we rode on the last tick
uint64_t g_lastPosUs = 0, g_lastStatsUs = 0, g_boardUs = 0;
int      g_boardMode = 0;
void*    g_prevGhost = nullptr;
float    g_prevG[3] = {};
uint64_t g_prevGUs = 0;
uint32_t s_frames = 0, s_ride = 0, s_rideOn = 0, s_rideOff = 0, s_native = 0, s_kick = 0, s_kickUnknown = 0, s_noHier = 0,
         s_kickFail = 0, s_boards = 0, s_pos = 0;
float    s_maxLag = 0.0f;

int RideOf(const sdk::naval::ship::Support& s, void** ghost) {   // the peer whose ghost is in our father's owner chain
    *ghost = nullptr;
    if (!s.father) return -1;
    for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) {
        void* g = peership::GhostEntity(peer);
        if (!g) continue;
        for (int k = 0; k < s.n; ++k) if (s.chain[k] == g) { *ghost = g; return peer; }
    }
    return -1;
}

void* FirstGhost(uint8_t* peerOut) {
    for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer)
        if (void* g = peership::GhostEntity(peer)) { *peerOut = peer; return g; }
    return nullptr;
}

void Tick(void*, uint64_t nowUs) {
    sdk::naval::ship::Support s;
    const bool have = sdk::naval::ship::LocalSupport(&s);
    void* ghost = nullptr;
    const int ride = have ? RideOf(s, &ghost) : -1;
    if (ride != g_ride) {
        if (ride >= 0) ++s_rideOn; else ++s_rideOff;
        LOGI("[WalkShip] ride %d -> %d ghost %p father %p vt %08X owner %p chain %d hier %p tb %lld\n", g_ride, ride, ghost, s.father,
             s.fatherVt, s.owner, s.n, s.hier, g_boardUs ? (long long)((nowUs - g_boardUs) / 1000) : -1LL);
        g_ride = ride;
    }
    ++s_frames; if (ride >= 0) ++s_ride;

    // the probe: our position in the nearest ghost's frame, twice a second within 60 m
    void* me = sdk::world::LocalPlayerEntity();
    HookMath::Transform pm;
    if (nowUs - g_lastPosUs >= kPosUs && me && sdk::naval::ship::EntityMatrix(me, &pm)) {
        const float p[3] = { pm.M41, pm.M42, pm.M43 };
        uint8_t best = 0; void* gh = nullptr; float bestD = kNearM; Frame bf{};
        for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) {
            void* g = peership::GhostEntity(peer);
            Frame f;
            if (!g || !FrameOf(g, f)) continue;
            const float dx = p[0] - f.t[0], dy = p[1] - f.t[1], dz = p[2] - f.t[2], d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (d < bestD) { bestD = d; best = peer; gh = g; bf = f; }
        }
        if (gh) {
            g_lastPosUs = nowUs; ++s_pos;
            float l[3]; ToLocal(bf, p, l);
            float sp = -1.0f;
            if (gh == g_prevGhost && g_prevGUs && nowUs > g_prevGUs) {
                const float dx = bf.t[0] - g_prevG[0], dy = bf.t[1] - g_prevG[1];
                sp = sqrtf(dx * dx + dy * dy) / ((float)(nowUs - g_prevGUs) / 1e6f);
            }
            g_prevGhost = gh; memcpy(g_prevG, bf.t, sizeof(g_prevG)); g_prevGUs = nowUs;
            void* onShip = sdk::naval::ship::OnShipRaw();
            LOGI("[WalkShip] pos peer %u ride %d tb %lld local %.2f %.2f %.2f world %.2f %.2f %.2f ghost %.2f %.2f %.2f gspeed %.2f onShip %d father %p vt %08X owner %p n %d hier %d\n",
                 best, ride == best ? 1 : 0, g_boardUs ? (long long)((nowUs - g_boardUs) / 1000) : -1LL, l[0], l[1], l[2], p[0], p[1], p[2],
                 bf.t[0], bf.t[1], bf.t[2], sp, onShip == gh ? 1 : (onShip ? 2 : 0), s.father, s.fatherVt, s.owner, s.n, s.hier ? 1 : 0);
        }
    }

    if (nowUs - g_lastStatsUs >= kStatsUs) {
        g_lastStatsUs = nowUs;
        LOGI("[Stats] walkship frames=%u ride=%u on=%u off=%u | writes native=%u kick=%u unknown=%u noHier=%u fail=%u maxLag=%.3f | "
             "pos=%u boards=%u exclusions=%u riding=%d\n", s_frames, s_ride, s_rideOn, s_rideOff, s_native, s_kick, s_kickUnknown, s_noHier,
             s_kickFail, s_maxLag, s_pos, s_boards, sdk::naval::ship::GhostExclusions(), g_ride);
    }
}

}  // namespace

bool Riding(unsigned char peer) { return g_on && g_ride >= 0 && g_ride == (int)peer; }

void AfterGhostWrite(unsigned char peer, void* ghost) {
    if (!g_on || !ghost) return;
    sdk::naval::ship::Support s;
    if (!sdk::naval::ship::LocalSupport(&s) || !s.father) return;
    void* g = nullptr;
    if (RideOf(s, &g) != (int)peer || g != ghost) return;
    if (!s.hier) { ++s_noHier; return; }
    float lag = -1.0f;
    const bool known = sdk::naval::ship::HierarchyLag(s.father, &lag);   // before: did slot 47's own update already run for it?
    if (!sdk::naval::ship::HierarchyUpdate(s.father)) { ++s_kickFail; return; }
    if (!known) ++s_kickUnknown;
    else if (lag > 0.001f) { ++s_kick; if (lag > s_maxLag) s_maxLag = lag; }
    else ++s_native;
}

int TestBoard(int mode, float x, float y, float z) {
    if (!g_on) return -1;
    void* me = sdk::world::LocalPlayerEntity();
    uint8_t peer = 0;
    void* ghost = FirstGhost(&peer);
    HookMath::Transform pm;
    Frame G;
    if (!me || !ghost || !sdk::naval::ship::EntityMatrix(me, &pm) || !FrameOf(ghost, G)) return -1;
    const float p[3] = { pm.M41, pm.M42, pm.M43 };
    const float Rp[3][3] = { { pm.M11, pm.M12, pm.M13 }, { pm.M21, pm.M22, pm.M23 }, { pm.M31, pm.M32, pm.M33 } };
    Frame S;   // the frame our spot and rotation are read in: our own ship (mode 2) or the ghost (mode 3)
    float l[3];
    if (mode == 2) {
        void* mine = sdk::naval::ship::PlayerShip();
        if (!mine || !FrameOf(mine, S)) return -1;
        ToLocal(S, p, l);
        l[0] += x; l[1] += y; l[2] += z;
    } else {
        S = G;
        l[0] = x; l[1] = y; l[2] = z;
    }
    float Rl[3][3], Rw[3][3];   // rotation rows in S, then on the ghost: Rl = Rp x S.R^T, Rw = Rl x G.R
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) Rl[i][j] = Rp[i][0] * S.R[j][0] + Rp[i][1] * S.R[j][1] + Rp[i][2] * S.R[j][2];
    for (int i = 0; i < 3; ++i) for (int k = 0; k < 3; ++k) Rw[i][k] = Rl[i][0] * G.R[0][k] + Rl[i][1] * G.R[1][k] + Rl[i][2] * G.R[2][k];
    float w[3]; ToWorld(G, l, w);
    HookMath::Transform m = pm;
    m.M11 = Rw[0][0]; m.M12 = Rw[0][1]; m.M13 = Rw[0][2];
    m.M21 = Rw[1][0]; m.M22 = Rw[1][1]; m.M23 = Rw[1][2];
    m.M31 = Rw[2][0]; m.M32 = Rw[2][1]; m.M33 = Rw[2][2];
    m.M41 = w[0]; m.M42 = w[1]; m.M43 = w[2];
    sdk::drive::Drive(me, m, true);
    g_boardUs = clock::NowUs(); g_boardMode = mode; ++s_boards;
    LOGI("[WalkShip] board mode %d peer %u ghost %p target local %.2f %.2f %.2f world %.2f %.2f %.2f from %.2f %.2f %.2f\n", mode, peer, ghost,
         l[0], l[1], l[2], w[0], w[1], w[2], p[0], p[1], p[2]);
    return 0;
}

void Init() {
    g_on = Cfg().walkPartnerShip != 0;
    if (!g_on) return;
    if (!Cfg().peerShip) { LOGE("[WalkShip] needs PeerShip=1 - off\n"); g_on = false; return; }
    sdk::naval::ship::ExcludeGhosts(true);
    tick::Register("walkship", 250, &Tick);   // after peership (245): its ghost write of this tick is done
    LOGI("[WalkShip] on: our own Jackdaw stays ours (ghosts excluded), a ghost we ride is written by this tick only, then its "
         "father's hierarchy update (0x0074F750) runs once more\n");
}

}  // namespace v2::walkship

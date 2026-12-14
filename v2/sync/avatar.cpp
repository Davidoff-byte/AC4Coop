// sync/avatar (docs/v2/ARCHITECTURE.md s2: local capture, remote puppet; docs/v2/design/phase2-foot.md).
//  - Local: every tick, capture (engine/avatar) and send kAvatarPose + kAvatarAnim with NetId owner << 24 | 1.
//  - Remote: per peer, an interpolation buffer of poses and a ring of anims stamped in host time. The tick samples
//    both at render time T = host now - PuppetDelayMs and publishes a plan (seqlock); the puppet's own Human update
//    applies it (engine/puppet Drive: the one writer of that body, R8). The tick spawns the body when the peer's
//    stream is live and in our world, and removes it when the peer is gone or elsewhere (v1 despawn rules).
#include "avatar.h"
#include "puppetlook.h"
#include "avatar_wire.h"
#include "kinds.h"
#include "peership.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/interp.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"
#include "../sdk/coop.h"
#include "../sdk/player.h"
#include "../sdk/combat.h"
#include "../sdk/entity.h"
#include "../sdk/puppet.h"
#include "../sdk/naval.h"
#include "../sdk/world.h"
#include "../net/net.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace v2::avatar {
namespace {

std::atomic<PuppetHook> g_puppetHook{nullptr};   // 3E: sync/owned AssassinPair (SetPuppetHook)
constexpr int64_t  kExtrapUs = 100000;      // v1 InterpMaxExtrapMs 100 (phase1.cpp:19624-19626)
constexpr uint64_t kStaleUs = 3000000;      // v1: peer absent > 180 frames (~3 s) -> despawn (18992-18996); v2: stop driving
constexpr uint64_t kGoneUs = 20000000;      // v2: despawn only after 20 s of silence (a reload takes ~5 s; run 16)
constexpr uint64_t kSpawnRetryUs = 2000000; // v1: 120 frames between spawn tries (19010)
constexpr uint64_t kStableUs = 1000000;     // v1: stable > 60 frames before the first spawn
// S-sea-defaults run 4 (2026-12-01, crash 0x00520FFC): after the guest's fast travel the host built its body 2 km away;
// 120 s later, in the host's own map pause, that body's component list (entity +0x60) was null and the next drive faulted in
// SetGlobalMatrixInternal. The body is kept within kFarM of our player and built within kNearM (UNVERIFIED: the distance at
// which the engine drops a far body's components; the crash case was 2 km).
constexpr float    kFarM = 800.0f, kNearM = 700.0f;

struct AnimSnap { int64_t stampUs; sdk::avatar::Anim anim; };

struct Plan {                                // tick -> the puppet's own update (seqlock)
    std::atomic<uint32_t> seq{0};
    HookMath::Transform   m;
    sdk::avatar::Anim  anim;
    int32_t               ctx = 0;
    uint8_t               valid = 0;
    // [Coop] PeerShipDeck (sync/peership DeckPlan): the partner aboard; this update writes its ghost (gm) and then the
    // body, so hull and helmsman come from one plan at one moment whatever order the engine runs the two updates in
    void*                 ghost = nullptr;
    HookMath::Transform   gm;
    uint64_t              planUs = 0;
    int64_t               sampleT = 0;   // host time the pose was sampled at (T = now - delay)
};

struct Remote {
    void*                 unplaced = nullptr; uint32_t unplacedGen = 0; sdk::puppet::LookUsed unplacedUsed;   // built, but AddToWorld refused (no world): placed on the next try
    uint32_t              lookHash = 0; uint64_t lookAtUs = 0; bool lookFull = true; int lookTries = 0;   // [Coop] PuppetLook
    uint32_t              lookPendHash = 0; uint64_t lookPendUs = 0;   // the look being waited for (its builder) and since when
    uint32_t              blendLerps = 0;   // [Coop] PuppetBlendLerp: plans whose blends were interpolated
    // [Coop] PuppetPauseIdle (tick): the last anim the peer showed standing still on foot, and the silence episode state
    sdk::avatar::Anim  idleAnim{};
    bool                  haveIdle = false, pauseIdle = false;
    float                 stillPos[3] = {};
    uint64_t              stillSinceUs = 0, pauseSinceUs = 0;
    uint32_t              pauseIdles = 0;
    // S-freerun amendment 1: the pose the own update applied and the sample time it came from (seqlock, own update -> tick)
    std::atomic<uint32_t> appSeq{0};
    float                 appPos[3] = {};
    int64_t               appT = 0;
    // tick thread
    bool                 have = false;
    uint64_t             worldId = 0, firstRxUs = 0, lastRxUs = 0, retryAtUs = 0;
    int32_t              ctx = 0;             // the peer's context in its newest pose
    float                target[3] = {};      // the last sampled (interpolated) position
    float                facing[2] = {};      // its matrix row 1 (x, y) at that sample (sync/regroup)
    bool                 aboard = false;      // that sample stood on its ghost's deck (DeckPlan)
    interp::Buffer       poses;
    AnimSnap             anims[16] = {};
    int                  animHead = 0, animN = 0;
    void*                ent = nullptr;
    uint32_t             gen = 0;             // tick::WorldGen() when ent was spawned (written before human is published)
    uint32_t             handle = 0;          // ent's own handle once it decodes (engine/npc StillIs), tick only
    uint32_t             forgets = 0;         // bodies the engine freed under us in a reload (tick.h WorldGen)
    uint32_t             farDrops = 0;        // bodies removed beyond kFarM
    uint32_t             poseN = 0, animRx = 0, aliasChanges = 0, lastAlias = 0, spawns = 0, spawnFails = 0, despawns = 0;
    uint32_t             how[6] = {};
    uint32_t             stallApplies = 0;    // own-update stall detector (tick)
    uint64_t             stallSinceUs = 0;
    bool                 stallLogged = false;
    sdk::puppet::Fail lastFail = sdk::puppet::Fail::None;
    sdk::player::gear::Set    gear;                // [Coop] PuppetGear: the local player's worn weapons cloned onto ent (tick only)
    uint64_t             gearAtUs = 0;        // when to try the clone (2 s after the spawn, its skeleton posed)
    bool                 gearTried = false;
    uint64_t             wloadRetryUs = 0; int wloadTries = 0;   // [Coop] PuppetWeaponLoad: re-attach while a template loads
    uint32_t             gearDrives = 0, gearMisses = 0;
    uint32_t             skinDiagN = 0, skinLastPose = 0, skinLastStamp = 0, skinSwaps = 0;   // [Coop] PuppetSkinDiag
    sdk::player::gear::Worn   worn[sdk::player::gear::kMax];   // [Coop] PuppetGear=2: the peer's last worn state (kAvatarGear)
    int                  wornN = 0;
    bool                 wornNew = false;
    uint32_t             wornRx = 0, wornApplies = 0, wornUnmatched = 0, wornChanges = 0, wornLines = 0;
    // shared
    std::atomic<void*>   human{nullptr};
    std::atomic<uint8_t> silent{0};           // game thread -> own update: no pose for >= 400 ms (DriveState::stale)
    Plan                 plan;
    std::atomic<int>     fightWant{0};        // sync/combat -> the own update: fight mode (phase 3c)
    std::atomic<uint64_t> deckAppliedUs{0};   // the own update -> sync/peership: planUs of the last ghost + body applied
    std::atomic<uint32_t> deckSeq{0};         // odd while the own update writes the ghost and the body (torn-read guard)
    std::atomic<int>     bhvSeen{-1};         // the own update -> sync/combat: 1 fight mode on and settled, 0 off, -1 not yet
    // the puppet's own update
    sdk::puppet::DriveState drive;
    uint16_t             lastPath[6] = {};    // its HumanGround path at the last change log (S-combat runs 4/6/7: it read
    uint64_t             pathLogUs = 0;       // 0/0/0/0/0/0 at every enter; logged on change, <= 2/s, <= 300 lines)
    uint32_t             pathLogs = 0;
};
Remote   g_remote[net::kMaxPeers];
std::atomic<void*> g_puppetPub[net::kMaxPeers];   // for engine-thread readers (guard sight)
uint32_t g_tx = 0, g_txFail = 0, g_noCapture = 0, g_decodeFail = 0;
uint64_t g_lastStatsUs = 0, g_localWorld = 0, g_lastPoseLogUs = 0;
float    g_localPos[3] = {};
uint16_t g_localPath[6] = {};   // the local player's HumanGround path this tick (diagnostics: 163 = in a fight)
bool     g_localHave = false;
// [Coop] SwapHidePuppet (krys 2026-12-12, runs s11-s13: after a sword / outfit change in the captain's cabin the camera went
// to the partner's puppet, on both copies, with or without the puppet being rebuilt): the change starts with the engine
// replacing its cached player builder (sub_12F9C90 writes [0x04DEEF94], then loads it; the new player Human follows
// ~0.3 s later). Our puppet is built from that same builder and selector. While a swap runs (from the builder change until
// 4 s after it, and 3 s after the player Human was replaced) the puppet is removed and not built. UNVERIFIED that the
// puppet is what the engine picks: the control run (Avatar=1) decides; this flag is the fix if it is.
uint64_t g_swapBuilder = 0, g_swapHoldUntilUs = 0; uint32_t g_swapSeen = 0, g_swapHides = 0;
bool SwapHold(uint64_t nowUs) {
    if (!Cfg().swapHidePuppet) return false;
    const uint64_t b = sdk::puppet::OwnBuilderId();
    if (b && g_swapBuilder && b != g_swapBuilder) {
        g_swapHoldUntilUs = nowUs + 4000000;
        LOGI("[Avatar] local player swap: builder %016llX -> %016llX, puppets held until the swap ends\n",
             (unsigned long long)g_swapBuilder, (unsigned long long)b);
    }
    if (b) g_swapBuilder = b;
    const uint32_t sw = tick::PlayerSwaps();
    if (sw != g_swapSeen) { g_swapSeen = sw; if (g_swapHoldUntilUs < nowUs + 3000000) g_swapHoldUntilUs = nowUs + 3000000; }
    // krys live 2026-12-13 guest crash 008AF868 (dump 14292): an F11 weapon give changes our worn weapons with no player swap
    // and no builder change, and the puppet's clones are copies of those weapons. Our worn weapons' (type, mesh) set is read
    // every 0.1 s; a change holds the puppets 3 s like a swap (their clones are made again from the new weapons).
    static uint64_t nextWornUs = 0; static uint32_t wornSig = 0;
    if (nowUs >= nextWornUs) {
        nextWornUs = nowUs + 100000;
        sdk::player::gear::Worn w[sdk::player::gear::kMax];
        const int n = sdk::player::gear::ReadWorn(w);
        if (n >= 0) {
            uint32_t h = 2166136261u ^ (uint32_t)n;
            for (int i = 0; i < n; ++i) {
                h = (h ^ w[i].type) * 0x01000193u;
                for (int k = 0; k < 8; ++k) h = (h ^ (uint32_t)((w[i].mesh >> (8 * k)) & 0xFF)) * 0x01000193u;
            }
            if (wornSig && h != wornSig) {
                if (g_swapHoldUntilUs < nowUs + 3000000) g_swapHoldUntilUs = nowUs + 3000000;
                LOGI("[Avatar] our worn weapons changed (%d now), puppets held 3 s\n", n);
            }
            wornSig = h;
        }
    }
    return nowUs < g_swapHoldUntilUs;
}
bool g_swapHold = false;
int32_t  g_localCtx = -1;

void OnPose(const net::InRecord& r) {
    if (r.peer >= net::kMaxPeers) return;
    sdk::avatar::Pose p;
    if (!avatarwire::DecodePose(r.rec, p)) { ++g_decodeFail; return; }
    Remote& v = g_remote[r.peer];
    const uint64_t now = net::HostNowUs();
    if (!v.have) {
        LOGI("[Avatar] first pose from peer %u: (%.1f, %.1f, %.1f) ctx %d world %016llX\n", r.peer, p.pos[0], p.pos[1],
             p.pos[2], p.contextId, (unsigned long long)p.worldId);
        v.firstRxUs = now;
    }
    if (v.worldId != p.worldId) { v.poses.Clear(); v.firstRxUs = now; }   // the peer changed world: a new track
    v.have = true; v.worldId = p.worldId; v.lastRxUs = now; v.ctx = p.contextId; ++v.poseN;
    interp::Pose ip;
    memcpy(ip.pos, p.pos, sizeof(ip.pos)); memcpy(ip.quat, p.quat, sizeof(ip.quat));
    v.poses.Push((int64_t)r.stampUs, ip);
}

void OnAnim(const net::InRecord& r) {
    if (r.peer >= net::kMaxPeers) return;
    sdk::avatar::Anim a;
    if (!avatarwire::DecodeAnim(r.rec, a)) { ++g_decodeFail; return; }
    Remote& v = g_remote[r.peer];
    if (a.alias != v.lastAlias) ++v.aliasChanges;
    v.lastAlias = a.alias; ++v.animRx;
    v.animHead = (v.animHead + 1) % 16;
    v.anims[v.animHead] = { (int64_t)r.stampUs, a };
    if (v.animN < 16) ++v.animN;
}

void OnGear(const net::InRecord& r) {
    if (r.peer >= net::kMaxPeers || Cfg().puppetGear < 2) return;
    Remote& v = g_remote[r.peer];
    sdk::player::gear::Worn w[sdk::player::gear::kMax]; int n = 0;
    if (!avatarwire::DecodeGear(r.rec, w, &n) || n > sdk::player::gear::kMax) { ++g_decodeFail; return; }
    ++v.wornRx;
    // a change (not the 1 Hz repeat) is logged: the S-gear2 oracle reads these against the sender's "[Gear] self" lines
    for (int i = 0; i < n; ++i) {
        const sdk::player::gear::Worn* o = nullptr;
        for (int j = 0; j < v.wornN; ++j) if (v.worn[j].type == w[i].type) o = &v.worn[j];
        if (o && o->kind == w[i].kind && o->bone == w[i].bone && o->hidden == w[i].hidden) continue;
        ++v.wornChanges;
        if (v.wornLines < 400) {
            ++v.wornLines;
            LOGI("[Gear] peer %u weapon type %02X: kind %u bone %u hidden %u local (%.3f, %.3f, %.3f) host %llu us\n", r.peer,
                 w[i].type, w[i].kind, w[i].bone, w[i].hidden, w[i].local.M41, w[i].local.M42, w[i].local.M43,
                 (unsigned long long)net::HostNowUs());
        }
    }
    memcpy(v.worn, w, sizeof(w[0]) * (size_t)n); v.wornN = n; v.wornNew = true;
}

// The newest anim stamped at or before T (the one the delayed pose shows); the oldest when T is before all of them.
const sdk::avatar::Anim* AnimAt(const Remote& v, int64_t T) {
    if (!v.animN) return nullptr;
    const AnimSnap* oldest = nullptr;
    for (int k = 0; k < v.animN; ++k) {
        const AnimSnap& s = v.anims[(v.animHead - k + 16) % 16];
        if (s.stampUs <= T) return &s.anim;
        oldest = &s;
    }
    return &oldest->anim;
}

// [Coop] PuppetBlendLerp (pistol aim, play56: "not completely accurate, can't handle high speed turns"): the blend factors
// (the aim grid weights of 1E8A301F / 6E447019, [Aim] self) between the two anims around T, as the pose is splined; the
// newer one's when the alias or the count differs. Everything else is the at-or-before anim's.
bool AnimLerp(const Remote& v, int64_t T, sdk::avatar::Anim& out) {
    const AnimSnap* before = nullptr; const AnimSnap* after = nullptr;
    for (int k = 0; k < v.animN; ++k) {
        const AnimSnap& s = v.anims[(v.animHead - k + 16) % 16];
        if (s.stampUs <= T) { before = &s; break; }
        after = &s;
    }
    if (!before || !after || after->stampUs <= before->stampUs) return false;
    const sdk::avatar::Anim& a0 = before->anim; const sdk::avatar::Anim& a1 = after->anim;
    if (a0.alias != a1.alias || a0.blendCount != a1.blendCount) return false;
    const float f = (float)(T - before->stampUs) / (float)(after->stampUs - before->stampUs);
    out = a0;
    for (int i = 0; i < a0.blendCount; ++i) out.blends[i] = a0.blends[i] + (a1.blends[i] - a0.blends[i]) * f;
    if (a0.ovAlias == a1.ovAlias && a0.ovBlendN == a1.ovBlendN)
        for (int i = 0; i < a0.ovBlendN; ++i) out.ovBlends[i] = a0.ovBlends[i] + (a1.ovBlends[i] - a0.ovBlends[i]) * f;
    return true;
}

void Publish(Remote& v, const HookMath::Transform& m, const sdk::avatar::Anim& a, int32_t ctx, void* ghost = nullptr,
             const HookMath::Transform* gm = nullptr, uint64_t planUs = 0, int64_t sampleT = 0) {
    const uint32_t s = v.plan.seq.load(std::memory_order_relaxed);
    v.plan.seq.store(s + 1, std::memory_order_release);       // odd: being written
    std::atomic_thread_fence(std::memory_order_release);
    v.plan.m = m; v.plan.anim = a; v.plan.ctx = ctx; v.plan.valid = 1;
    v.plan.ghost = ghost; if (gm) v.plan.gm = *gm; v.plan.planUs = planUs; v.plan.sampleT = sampleT;
    v.plan.seq.store(s + 2, std::memory_order_release);
}

void Despawn(Remote& v, uint8_t id, const char* why) {
    if (!v.ent) return;
    v.human.store(nullptr, std::memory_order_release);       // the own update stops touching it first
    g_puppetPub[id].store(nullptr, std::memory_order_release);
    v.fightWant.store(0); v.bhvSeen.store(-1);
    sdk::player::gear::Release(v.gear, false); v.gearTried = false;
    sdk::puppet::Remove(v.ent);                           // deferred by the engine to the next frame
    LOGI("[Avatar] puppet of peer %u removed (%s)\n", id, why);
    v.ent = nullptr; ++v.despawns;   // v.drive is reset at the next spawn (an own update may still be inside Drive now)
}

// The world was reloaded after v.ent was spawned: the engine freed that body with every other one in the world (S-combat
// runs 2-7: its Human never updated again after the host player's reload, and its memory changed), so no engine call on
// it. The next TickRemote spawns a new one once the peer's stream has been stable again.
void Forget(Remote& v, uint8_t id, uint64_t hostNow, bool reload) {
    v.human.store(nullptr, std::memory_order_release);
    g_puppetPub[id].store(nullptr, std::memory_order_release);
    v.fightWant.store(0); v.bhvSeen.store(-1);
    if (reload)
        LOGW("[Avatar] puppet of peer %u forgotten: the world was reloaded (gen %u -> %u), which freed it; a new one follows\n", id,
             v.gen, tick::WorldGen());
    else
        LOGW("[Avatar] puppet of peer %u forgotten: its handle no longer names it (the engine freed it); a new one follows\n", id);
    sdk::player::gear::Release(v.gear, true); v.gearTried = false;   // freed with the world: only the pointers go
    v.ent = nullptr; v.handle = 0; ++v.forgets;
    v.firstRxUs = hostNow; v.retryAtUs = hostNow + kSpawnRetryUs;   // let the new world settle (v1: 120 frames)
}

void TickRemote(uint8_t id, Remote& v, uint64_t hostNow) {
    if (v.ent && v.gen != tick::WorldGen()) Forget(v, id, hostNow, true);
    if (v.ent && !v.handle) v.handle = sdk::entity::HandleOf(v.ent);   // from the first tick its handle decodes to it
    if (v.ent && v.handle && !sdk::entity::StillIs(v.handle, v.ent)) Forget(v, id, hostNow, false);
    if (!v.have) return;
    // A short silence (the peer's reload or load screen, ~5 s) keeps the body where it stands: S-combat run 16's guest
    // crashed in BuildEntityWithSelector rebuilding the host's body 4 s after removing it for the host's reload (the
    // cached builder / selector the build reuses are not always valid later). Gone = silent for kGoneUs.
    const bool gone = hostNow - v.lastRxUs >= kGoneUs;
    const bool live = net::PeerLive(id) && hostNow - v.lastRxUs < kStaleUs;
    if (gone || (g_localWorld && v.worldId != g_localWorld)) {
        Despawn(v, id, gone ? "peer silent" : "other world");
        if (gone) { v.have = false; v.poses.Clear(); v.animN = 0; }
        return;
    }
    // [Coop] PuppetPauseIdle: a live partner silent for 400 ms (its map / menu / pause stops its tick) stands in its idle anim
    const bool silent = hostNow - v.lastRxUs >= 400000;
    v.silent.store(silent ? 1 : 0, std::memory_order_release);
    const bool idleHold = Cfg().puppetPauseIdle && silent && v.haveIdle && v.ctx == 4 && net::PeerLive(id) && v.ent;
    if (!live && !idleHold) return;   // waiting for the peer: no new plan, the body holds its last pose
    const int64_t T = (int64_t)hostNow - (int64_t)Cfg().puppetDelayMs * 1000;
    interp::Pose p;
    const interp::How how = v.poses.Sample(T, kExtrapUs, p);
    if (how == interp::How::Empty) return;
    ++v.how[(int)how];
    const sdk::avatar::Anim* a = AnimAt(v, T);
    sdk::avatar::Anim lerped;
    if (a && Cfg().puppetBlendLerp && AnimLerp(v, T, lerped)) { a = &lerped; ++v.blendLerps; }
    if (Cfg().puppetPauseIdle && a) {
        if (!silent && v.ctx == 4) {   // learn the idle anim from fresh poses only (a held pose is still by construction)
            const float mv = fabsf(p.pos[0] - v.stillPos[0]) + fabsf(p.pos[1] - v.stillPos[1]) + fabsf(p.pos[2] - v.stillPos[2]);
            if (mv < 0.002f) {
                if (!v.stillSinceUs) v.stillSinceUs = hostNow;
                else if (hostNow - v.stillSinceUs >= 500000) { v.idleAnim = *a; v.haveIdle = true; }
            } else {
                v.stillSinceUs = 0;
            }
        } else if (!silent) {
            v.stillSinceUs = 0;
        }
        v.stillPos[0] = p.pos[0]; v.stillPos[1] = p.pos[1]; v.stillPos[2] = p.pos[2];
        if (idleHold) {
            if (!v.pauseIdle) {
                v.pauseIdle = true; v.pauseSinceUs = hostNow; ++v.pauseIdles;
                LOGI("[Avatar] peer %u silent %llu ms: idle pose (alias %08X, was %08X) host %llu us\n", id,
                     (unsigned long long)((hostNow - v.lastRxUs) / 1000), v.idleAnim.alias, a->alias, (unsigned long long)hostNow);
            }
            a = &v.idleAnim;
        } else if (v.pauseIdle && !silent) {
            v.pauseIdle = false;
            LOGI("[Avatar] peer %u back after %llu ms of idle pose host %llu us\n", id,
                 (unsigned long long)((hostNow - v.pauseSinceUs) / 1000), (unsigned long long)hostNow);
        }
    }
    if (v.ent && v.drive.noComponents) {   // the engine took its components: forget it, no engine call (see kFarM)
        LOGW("[Avatar] puppet of peer %u lost its component list (%u skipped drives): forgotten\n", id, v.drive.noComponents);
        v.human.store(nullptr, std::memory_order_release);   // no own update, no reader takes the shell from here on
        g_puppetPub[id].store(nullptr, std::memory_order_release);
        Forget(v, id, hostNow, false);
        return;
    }
    if (g_localHave) {
        const float d = hypotf(p.pos[0] - g_localPos[0], p.pos[1] - g_localPos[1]);
        if (v.ent && d > kFarM) { Despawn(v, id, "far: over 800 m"); ++v.farDrops; return; }
        if (!v.ent && d > kNearM) return;
    }
    // [Coop] PuppetLook: a body built with another look than the partner's latest (it changed outfit, or its record came
    // after the build), or without all of it (its builder not loaded here yet: mode 3 asked for it), is built again
    // krys 2026-12-13 ("takes a minute"; live 28044: record at 72.5 s, rebuilt at 74.9 with no builder (our reference only),
    // 89.9 (load asked), 104.9 (builder 1): 32 s, up to 47 s, all three on the 15 s rebuild gap). Now the partner's builder
    // is taken and asked for every tick while the look differs, and the body is rebuilt as soon as it is loaded (2 s
    // apart at least), or after 10 s with what is here; the 15 s gap stays only for the incomplete retries.
    if (v.ent && Cfg().puppetLook) {
        const uint32_t h = puppetlook::HashOf(id);
        if (h && (h != v.lookHash || (!v.lookFull && v.lookTries < 6))) {
            sdk::puppet::Look lk;
            const bool hv = puppetlook::Get(id, &lk);
            const bool ready = !hv || lk.mode < 2 || sdk::puppet::BuilderReady(lk.builderId, lk.mode >= 3) == 1;
            if (h != v.lookPendHash) { v.lookPendHash = h; v.lookPendUs = hostNow; }
            // an incomplete body whose missing part was the partner's builder, now loaded: also within 2 s
            const bool builderNow = ready && hv && lk.builderId && lk.builderId != sdk::puppet::OwnBuilderId();
            const uint64_t gap = h != v.lookHash || builderNow ? 2000000ull : 15000000ull;
            if (hostNow - v.lookAtUs >= gap && (ready || hostNow - v.lookPendUs >= 10000000ull || h == v.lookHash)) {
                if (h == v.lookHash) ++v.lookTries; else v.lookTries = 0;
                v.lookAtUs = hostNow;
                LOGI("[PLook] peer %u: rebuild %.1f s after the look arrived, builder %s\n", id, (hostNow - v.lookPendUs) / 1e6,
                     ready ? "ready" : "not loaded yet (10 s waited)");
                Despawn(v, id, h != v.lookHash ? "look changed" : "look incomplete");
                return;
            }
        }
    }
    if (g_swapHold) {
        if (v.ent) { ++g_swapHides; Despawn(v, id, "local player swap (sword / outfit change)"); }
        return;
    }
    if (!v.ent) {
        if (!g_localWorld || hostNow - v.firstRxUs < kStableUs || hostNow < v.retryAtUs) return;
        sdk::puppet::Fail why;
        sdk::puppet::Look look; sdk::puppet::LookUsed used;
        const bool haveLook = puppetlook::Get(id, &look);
        void* ent = nullptr;
        if (v.unplaced && v.unplacedGen == tick::WorldGen()) { ent = v.unplaced; used = v.unplacedUsed; }   // a body built last time
        else ent = sdk::puppet::Build(why, haveLook ? &look : nullptr, &used);
        v.unplaced = nullptr;
        if (!ent) {
            ++v.spawnFails; v.lastFail = why; v.retryAtUs = hostNow + kSpawnRetryUs;
            LOGW("[Avatar] puppet of peer %u: %s\n", id, sdk::puppet::FailName(why));
            return;
        }
        if (!sdk::puppet::AddToWorld(ent, p.pos)) {   // no current world: keep the body and place it on the next try (no rebuild)
            v.unplaced = ent; v.unplacedGen = tick::WorldGen(); v.unplacedUsed = used; ++v.spawnFails; v.retryAtUs = hostNow + kSpawnRetryUs;
            LOGW("[Avatar] puppet of peer %u: built %p but not added to the world (no current world); next try in %llu ms\n", id, ent,
                 (unsigned long long)(kSpawnRetryUs / 1000));
            return;
        }
        v.ent = ent; v.gen = tick::WorldGen(); v.handle = 0; ++v.spawns;
        if (haveLook) {
            v.lookHash = puppetlook::HashOf(id); v.lookAtUs = hostNow;
            // the partner's builder is our own (one save, one outfit): built with it, complete (b43ca37: 'look incomplete' every 15 s)
            v.lookFull = used.keys && (look.mode < 2 || used.builder || look.builderId == 0 || look.builderId == sdk::puppet::OwnBuilderId());
            puppetlook::NoteBuilt(id, used);
        } else { v.lookHash = 0; v.lookFull = true; }
        v.gearTried = false; v.gearAtUs = hostNow + 2000000;
        v.drive = sdk::puppet::DriveState{};
        v.human.store(sdk::puppet::HumanOf(ent), std::memory_order_release);
        sdk::coop::Adopt(v.human.load(std::memory_order_relaxed));   // [Coop] CoopClasses: the puppet becomes a CoopHuman
        g_puppetPub[id].store(ent, std::memory_order_release);
        LOGI("[Avatar] puppet of peer %u spawned: entity %p human %p at (%.1f, %.1f, %.1f)\n", id, ent, v.human.load(),
             p.pos[0], p.pos[1], p.pos[2]);
    }
    HookMath::Quaternion q; q.x = p.quat[0]; q.y = p.quat[1]; q.z = p.quat[2]; q.w = p.quat[3];
    HookMath::Transform m;
    HookMath::ToMatrix(&q, &m);
    m.M41 = p.pos[0]; m.M42 = p.pos[1]; m.M43 = p.pos[2]; m.M44 = 1.0f;
    // [Coop] PeerShipDeck: aboard its ship, the partner stands on its ghost's deck (sync/peership, same tick and sample)
    // instead of at its own buffered world pose: the two buffers run at different delays (v1 PuppetOnGhost). With a ghost
    // in the plan, the own update writes that ghost first (S-sea-aboard run 1: the host's body lagged its ghost a frame).
    void* ghost = nullptr; HookMath::Transform gm; uint64_t planUs = 0;
    if (peership::DeckPlan(id, &m, &ghost, &gm, &planUs)) { p.pos[0] = m.M41; p.pos[1] = m.M42; p.pos[2] = m.M43; }
    // [Dev] ShowPartnerAt / ShowPartnerSecs (test rig: the rig's frames show only this copy's own camera): from N s after the
    // puppet's first spawn, for S s, the partner's puppet stands 3 m in front of our player, facing us, so a frame of our own
    // view shows its outfit and weapons. Only the puppet's pose here; nothing sent. Not aboard a ghost.
    if (const int at = Cfg().devShowPartnerAt; at > 0 && !ghost && v.ent) {
        static uint64_t firstUs[net::kMaxPeers] = {}; static bool logged[net::kMaxPeers][2] = {};
        if (!firstUs[id]) firstUs[id] = hostNow;
        const uint64_t from = firstUs[id] + (uint64_t)at * 1000000ull, to = from + (uint64_t)(Cfg().devShowPartnerSecs > 0 ? Cfg().devShowPartnerSecs : 40) * 1000000ull;
        HookMath::Transform me;
        void* self = sdk::world::LocalPlayerEntity();
        if (hostNow >= from && hostNow < to && self && mem::Read((uintptr_t)self + 0x10, &me)) {
            // c697c62: "3 m along (M21, M22)" put the puppet at x - 3 (row 2 = (-1, 0)) and no frame showed it, so which matrix
            // row is our facing is UNVERIFIED: the window cycles 4 placements of 10 s each (+row 2, -row 2, +row 1, -row 1),
            // each logged, and the frame that shows the puppet names the forward axis.
            static const char* const kDir[4] = { "+row2 (M21,M22)", "-row2", "+row1 (M11,M12)", "-row1" };
            const int d = (int)(((hostNow - from) / 10000000ull) % 4);
            float fx = d < 2 ? me.M21 : me.M11, fy = d < 2 ? me.M22 : me.M12;
            if (d & 1) { fx = -fx; fy = -fy; }
            const float fl = sqrtf(fx * fx + fy * fy);
            if (fl > 0.1f) {
                m = me;
                m.M41 = me.M41 + 3.0f * fx / fl; m.M42 = me.M42 + 3.0f * fy / fl; m.M43 = me.M43;
                p.pos[0] = m.M41; p.pos[1] = m.M42; p.pos[2] = m.M43;
                static int lastD[net::kMaxPeers] = {};   // d + 1; 0 = none yet
                if (lastD[id] != d + 1) {
                    lastD[id] = d + 1;
                    LOGI("[Show] partner %u's puppet 3 m along %s of our player: at (%.2f, %.2f, %.2f), we at (%.2f, %.2f, %.2f); row1 (%.2f, %.2f) row2 (%.2f, %.2f) host %llu us\n",
                         id, kDir[d], m.M41, m.M42, m.M43, me.M41, me.M42, me.M43, me.M11, me.M12, me.M21, me.M22, (unsigned long long)net::HostNowUs());
                }
            }
        } else if (hostNow >= to && !logged[id][1]) { logged[id][1] = true; LOGI("[Show] partner %u's puppet back at its own pose\n", id); }
    }
    static const sdk::avatar::Anim kNone{};
    v.target[0] = p.pos[0]; v.target[1] = p.pos[1]; v.target[2] = p.pos[2];
    v.facing[0] = m.M21; v.facing[1] = m.M22; v.aboard = ghost != nullptr;
    Publish(v, m, a ? *a : kNone, v.ctx, ghost, ghost ? &gm : nullptr, planUs, T);
    // [Coop] PuppetGear (bug 7 remainder): the local player's worn weapons, cloned once, ride the puppet's bones. The bone
    // pose read here is the one the engine finished last frame (one frame behind the body, like every tick read).
    if (Cfg().puppetGear && v.ent) {
        if (v.gearTried && v.wloadRetryUs && hostNow >= v.wloadRetryUs) {   // [Coop] PuppetWeaponLoad: attach again (ask / pick up)
            v.wloadRetryUs = 0; ++v.wloadTries;
            LOGI("[WeaponLoad] peer %u: re-attach %d (a partner weapon template was asked for or is loading)\n", id, v.wloadTries);
            sdk::player::gear::Release(v.gear, false); v.gearTried = false; v.gearAtUs = hostNow;
        }
        if (!v.gearTried && hostNow >= v.gearAtUs) {
            sdk::puppet::Look lk;
            const bool meshes = Cfg().puppetWeapons && puppetlook::Get(id, &lk) && lk.nw > 0;
            // [Coop] PuppetWeaponTemplates: per partner weapon type, its own template entity when its item differs from ours
            // and the game's item table has it loaded here (engine/itemtable; never a load request)
            uint8_t ty[8] = {}; uint64_t it[8] = {}, me[8] = {}; void* tp[8] = {}; int nt = 0, found = 0;
            if (Cfg().puppetWeaponTemplates && puppetlook::OwnItemsKnown() && (nt = puppetlook::Items(id, ty, it)) > 0) {
                for (int k = 0; k < nt; ++k) {
                    if (meshes) for (int j = 0; j < lk.nw; ++j) if (lk.wtype[j] == ty[k]) me[k] = lk.wmesh[j];
                    if (!it[k] || it[k] == puppetlook::OwnItem(ty[k])) continue;
                    bool inTable = false;
                    tp[k] = sdk::player::items::TemplateOf(it[k], &inTable);
                    if (tp[k]) ++found;
                    bool al = false;
                    const uint64_t lid = !tp[k] && inTable ? sdk::player::items::LoadIdOf(it[k], &al) : 0;
                    char tail[96] = "";
                    if (lid && Cfg().puppetWeaponLoad) {   // ask the loading thread for it, as sub_12FA080 does; used at a later attach
                        const sdk::puppet::WeaponLoad wl = sdk::puppet::AskWeaponEntity(lid, hostNow);
                        if (wl.state == sdk::puppet::WeaponLoad::Loaded) {
                            // our slot has it; the item table's own handle may be another container (UNVERIFIED): use the
                            // object only when its vtable is that of our own loaded template of this type
                            // (at sea our own worn items read 0: any loaded player weapon template's vtable)
                            const uint32_t ovt = sdk::player::items::LoadedWeaponVt();
                            if (ovt && ovt == wl.vt) { tp[k] = wl.obj; ++found; }
                            LOGI("[WeaponLoad] peer %u type %u item %016llX entity %016llX: arrived in our slot %p (vt %08X; a loaded weapon template's vt %08X): %s\n",
                                 id, ty[k], (unsigned long long)it[k], (unsigned long long)lid, wl.obj, wl.vt, ovt,
                                 tp[k] ? "template attach" : "not used (vtable differs or no loaded template)");
                        } else {
                            LOGI("[WeaponLoad] peer %u type %u item %016llX entity %016llX (AlwaysLoaded %d): %s%s\n", id, ty[k],
                                 (unsigned long long)it[k], (unsigned long long)lid, al ? 1 : 0, sdk::puppet::WeaponLoadName(wl.state),
                                 wl.state == sdk::puppet::WeaponLoad::Asked ? " (sub_A2A6C0, the args of sub_12FA080 0x012FA3D7; our slot, no callback)" : "");
                            if (wl.state != sdk::puppet::WeaponLoad::NoSlot && v.wloadTries < 12) v.wloadRetryUs = hostNow + 5000000;
                        }
                    }
                    if (lid && !Cfg().puppetWeaponLoad) sprintf_s(tail, sizeof(tail), "; the game's build would load entity %016llX (AlwaysLoaded %d, sub_12FA080), not asked", (unsigned long long)lid, al ? 1 : 0);
                    LOGI("[Gear] peer %u type %u item %016llX: %s%s\n", id, ty[k], (unsigned long long)it[k],
                         tp[k] ? "template loaded here" : inTable ? "in the item table, entity not loaded here (our own kept)" : "not in the item table (our own kept)", tail);
                }
            }
            const int n = nt > 0 ? sdk::player::gear::Attach(v.ent, v.gear, ty, me, nt, found ? tp : nullptr)
                                 : sdk::player::gear::Attach(v.ent, v.gear, meshes ? lk.wtype : nullptr, meshes ? lk.wmesh : nullptr, meshes ? lk.nw : 0);
            if (n >= 0 && v.gear.meshPending) v.lookFull = false;   // rebuilt later (the look-incomplete path) once the mesh loaded
            if (n >= 0) { v.gearTried = true; v.wornNew = v.wornN > 0; LOGI("[Gear] puppet of peer %u: %d clone(s)\n", id, n); }
            else v.gearAtUs = hostNow + 1000000;
        }
        if (Cfg().puppetGear >= 2 && v.wornNew && v.gear.n) {   // the peer's draw / sheath / hide, matched by WeaponType
            const int m = sdk::player::gear::Apply(v.gear, v.worn, v.wornN);
            ++v.wornApplies; v.wornUnmatched += (uint32_t)(v.wornN - m); v.wornNew = false;
        }
        if (Cfg().puppetSkinDiag && v.ent && (++v.skinDiagN % 6) == 0) {   // ~10 Hz at 60 fps, before our own pose refresh
            sdk::player::gear::SkinSnap sn;
            if (sdk::player::gear::SkinProbe(v.ent, sn)) {
                const float* e = sn.ent;
                if (sn.pose != v.skinLastPose || sn.stamp != v.skinLastStamp) ++v.skinSwaps;
                v.skinLastPose = sn.pose; v.skinLastStamp = sn.stamp;
                LOGI("[Skin] peer %u t=%llu ent=%.3f,%.3f,%.3f root=%.3f,%.3f,%.3f d=%.3f flags=%02X pose=%08X stamp=%u swaps=%u ctx=%d\n", id,
                     (unsigned long long)hostNow, e[0], e[1], e[2], sn.root[0], sn.root[1], sn.root[2],
                     sqrtf((e[0] - sn.root[0]) * (e[0] - sn.root[0]) + (e[1] - sn.root[1]) * (e[1] - sn.root[1]) +
                           (e[2] - sn.root[2]) * (e[2] - sn.root[2])), sn.flags, sn.pose, sn.stamp, v.skinSwaps, v.ctx);
            }
        }
        if (v.gear.n) { if (sdk::player::gear::Drive(v.ent, v.gear) == v.gear.n) ++v.gearDrives; else ++v.gearMisses; }
    }
}

// [Coop] PuppetGear=2: our worn weapons to every peer, on change (at most every 100 ms) and once a second.
sdk::player::gear::Worn g_wornSent[sdk::player::gear::kMax];
int      g_wornSentN = -1;
uint64_t g_wornNextUs = 0, g_wornRepeatUs = 0;
uint32_t g_wornTx = 0, g_wornSelfChanges = 0, g_wornSelfLines = 0;

void GearSend(uint64_t nowUs) {
    if (nowUs < g_wornNextUs) return;
    sdk::player::gear::Worn w[sdk::player::gear::kMax];
    const int n = sdk::player::gear::ReadWorn(w);
    bool changed = n != g_wornSentN;
    for (int i = 0; i < n; ++i) {
        const sdk::player::gear::Worn* o = nullptr;
        for (int j = 0; j < g_wornSentN; ++j) if (g_wornSent[j].type == w[i].type) o = &g_wornSent[j];
        bool d = !o || o->kind != w[i].kind || o->bone != w[i].bone || o->hidden != w[i].hidden;
        const float* a = &w[i].local.M11; const float* b = o ? &o->local.M11 : a;
        for (int j = 0; j < 16 && !d; ++j) d = fabsf(a[j] - b[j]) > 0.002f;
        if (!d) continue;
        changed = true;
        if (o && (o->kind != w[i].kind || o->bone != w[i].bone || o->hidden != w[i].hidden)) ++g_wornSelfChanges;
        if (g_wornSelfLines < 400) {
            ++g_wornSelfLines;
            LOGI("[Gear] self weapon type %02X: kind %u bone %u hidden %u local (%.3f, %.3f, %.3f) host %llu us\n", w[i].type,
                 w[i].kind, w[i].bone, w[i].hidden, w[i].local.M41, w[i].local.M42, w[i].local.M43,
                 (unsigned long long)net::HostNowUs());
        }
    }
    if (!changed && nowUs < g_wornRepeatUs) return;
    uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
    net::Writer wr(body, sizeof(body));
    const size_t off = net::BeginState(wr, net::HostNowUs());
    net::Record r; r.netId = avatarwire::AvatarId(net::SelfId());
    avatarwire::EncodeGear(w, n, r);
    const bool ok = net::AddRecord(wr, r);
    net::EndCount(wr, off, 1);
    if (ok && net::SendState(body, wr.size())) ++g_wornTx;
    memcpy(g_wornSent, w, sizeof(w[0]) * (size_t)(n > 0 ? n : 0)); g_wornSentN = n;
    g_wornNextUs = nowUs + 100000; g_wornRepeatUs = nowUs + 1000000;
}

// [Log] Ctl (bugs 2 and 7): one line per change of a body's controller set; slot 0..kMaxPeers-1 the puppets, kMaxPeers ours.
uint32_t g_ctlSig[net::kMaxPeers + 1] = {};
std::atomic<uint32_t> g_ctlLines{0};
void CtlLog(void* human, int slot, const char* who, uint8_t peer) {
    sdk::avatar::Ctl c[24];
    const int n = sdk::avatar::Controllers(human, c, 24);
    if (n < 0) return;
    uint32_t sig = 2166136261u;
    for (int i = 0; i < n; ++i) { sig = (sig ^ c[i].key) * 16777619u; sig = (sig ^ c[i].alias) * 16777619u; }
    if (sig == g_ctlSig[slot] || g_ctlLines.fetch_add(1, std::memory_order_relaxed) >= 6000) return;
    g_ctlSig[slot] = sig;
    char b[700]; int o = sprintf_s(b, "[Ctl] %s peer=%u t=%llu n=%d", who, peer, (unsigned long long)net::HostNowUs(), n);
    for (int i = 0; i < n && o > 0 && o < 660; ++i) o += sprintf_s(b + o, sizeof(b) - o, " %X:%08X", c[i].key, c[i].alias);
    LOGI("%s\n", b);
}

// [Aim] pup (Log.Ctl): after the drive, the puppet's own blend factors 0..3 on (0,0) and (1,1) beside the ones it was given,
// on change, with the plan's host time: the differential against the owner's [Aim] self lines (same host time - delay).
void AimPup(void* human, uint8_t id, const sdk::avatar::Anim& a) {
    static float s_last[net::kMaxPeers][4] = {}; static uint32_t s_lines = 0;
    float b[4] = {};
    for (int i = 0; i < 4 && i < a.blendCount; ++i) b[i] = a.blends[i];
    bool moved = false;
    for (int i = 0; i < 4; ++i) moved = moved || fabsf(b[i] - s_last[id][i]) > 0.05f;
    if (!moved || s_lines >= 3000) return;
    ++s_lines; memcpy(s_last[id], b, sizeof(b));
    float p0[4] = {}, p1[4] = {}; uint32_t c0 = 0, c1 = 0;
    sdk::puppet::BlendsOf(human, 0, 0, p0, &c0); sdk::puppet::BlendsOf(human, 1, 1, p1, &c1);
    LOGI("[Aim] pup peer=%u given %08X %.3f %.3f %.3f %.3f | (0,0) %08X %.3f %.3f %.3f %.3f | (1,1) %08X %.3f %.3f %.3f %.3f delay %d ms host %llu us\n", id,
         a.alias, b[0], b[1], b[2], b[3], c0, p0[0], p0[1], p0[2], p0[3], c1, p1[0], p1[1], p1[2], p1[3], Cfg().puppetDelayMs,
         (unsigned long long)net::HostNowUs());
}

// The puppet's own Human update: apply the newest plan (seqlock read; a torn read is skipped this frame).
void OwnUpdate(void* human) {
    for (uint8_t id = 0; id < net::kMaxPeers; ++id) {
        Remote& v = g_remote[id];
        if (!human || v.human.load(std::memory_order_acquire) != human) continue;
        if (v.gen != tick::WorldGen()) return;   // a reload since the spawn: this address may be another body now
        const uint32_t s1 = v.plan.seq.load(std::memory_order_acquire);
        if (s1 & 1) return;
        HookMath::Transform m = v.plan.m;
        sdk::avatar::Anim a = v.plan.anim;
        const int32_t ctx = v.plan.ctx;
        const uint8_t valid = v.plan.valid;
        void* const ghost = v.plan.ghost;
        HookMath::Transform gm = v.plan.gm;
        const uint64_t planUs = v.plan.planUs;
        const int64_t sampleT = v.plan.sampleT;
        std::atomic_thread_fence(std::memory_order_acquire);
        if (v.plan.seq.load(std::memory_order_relaxed) != s1 || !valid) return;
        const bool deck = ghost && sdk::naval::ship::IsShip(ghost);
        if (deck) {   // the ghost first, then the body on its deck (same plan); deckSeq odd while the two are written
            v.deckSeq.fetch_add(1, std::memory_order_acq_rel);
            sdk::naval::ship::Drive(ghost, gm, true);
        }
        v.drive.fight = v.fightWant.load(std::memory_order_acquire) != 0;
        v.drive.overlay = Cfg().puppetOverlay != 0;
        v.drive.navReplica = Cfg().navReplica != 0;
        v.drive.retargetFrames = Cfg().puppetRetarget;   // movement SDK phase 4 PoC (default 0)
        v.drive.stale = v.silent.load(std::memory_order_acquire) != 0;
        sdk::puppet::Drive(v.ent, human, m, a, ctx, v.drive);
        {   // what was applied, from which sample (S-freerun)
            const uint32_t q = v.appSeq.load(std::memory_order_relaxed);
            v.appSeq.store(q + 1, std::memory_order_release);
            std::atomic_thread_fence(std::memory_order_release);
            v.appPos[0] = v.drive.actual[0]; v.appPos[1] = v.drive.actual[1]; v.appPos[2] = v.drive.actual[2]; v.appT = sampleT;
            v.appSeq.store(q + 2, std::memory_order_release);
        }
        if (v.drive.ovRel.ready) {   // [Coop] PuppetOverlay: one line per peer overlay release (DriveState::OvRel)
            const sdk::puppet::DriveState::OvRel& r = v.drive.ovRel;
            static const char* const kOut[] = { "empty", "still playing", "overlay back" };
            LOGI("[Aim] ovrel peer=%u was %08X: %s after %llu ms / %u frames, stops %u ctrls %u, blocked %u frames (primary %08X ly=%u), cur %08X\n",
                 id, r.wasAlias, kOut[r.outcome], (unsigned long long)r.ms, r.frames, r.stops, r.ctrls, r.blocked, r.blockAlias, r.blockLayer, r.cur);
            v.drive.ovRel.ready = false;
        }
        if (Cfg().logCtl) CtlLog(human, id, "pup", id);
        if (Cfg().logCtl && a.alias && a.blendCount) AimPup(human, id, a);
        if (deck) { v.deckAppliedUs.store(planUs, std::memory_order_release); v.deckSeq.fetch_add(1, std::memory_order_acq_rel); }
        if (Cfg().puppetNav) sdk::puppet::NavTick(v.ent, v.drive);   // after the matrix write: the nav location follows it
        v.bhvSeen.store(v.drive.fight && v.drive.lastFight && v.drive.switchCd == 0 ? 1 : v.drive.fight ? -1 : 0,
                        std::memory_order_release);
        if (PuppetHook fn = g_puppetHook.load(std::memory_order_acquire)) fn(id, v.ent, human);   // 3E AssassinPair
        uint16_t pp[6] = {};
        if (v.pathLogs < 300 && sdk::combat::fight::Path(human, pp) && memcmp(pp, v.lastPath, sizeof(pp)) != 0) {
            const uint64_t now = clock::NowUs();
            if (now - v.pathLogUs >= 500000) {
                v.pathLogUs = now; ++v.pathLogs;
                LOGI("[Avatar] puppet path %u/%u/%u/%u/%u/%u (was %u/%u/%u/%u/%u/%u) copied alias %08X ctx %d fight %d\n", pp[0],
                     pp[1], pp[2], pp[3], pp[4], pp[5], v.lastPath[0], v.lastPath[1], v.lastPath[2], v.lastPath[3],
                     v.lastPath[4], v.lastPath[5], a.alias, ctx, v.drive.fight ? 1 : 0);
                memcpy(v.lastPath, pp, sizeof(pp));
            }
        }
        return;
    }
}

void Tick(void*, uint64_t nowUs) {
    sdk::avatar::Pose p; sdk::avatar::Anim a;
    const bool captured = sdk::avatar::CaptureLocal(p, a);
    { void* me = tick::PlayerHuman(); if (!me || !sdk::combat::fight::Path(me, g_localPath)) memset(g_localPath, 0, sizeof(g_localPath)); }
    g_localWorld = captured ? p.worldId : 0;
    g_localHave = captured;
    g_localCtx = captured ? p.contextId : -1;
    if (captured) memcpy(g_localPos, p.pos, sizeof(g_localPos));
    if (Cfg().logCtl && captured) CtlLog(tick::PlayerHuman(), net::kMaxPeers, "self", net::SelfId());
    if (Cfg().logCtl && captured && a.ovAlias) {   // [Aim]: our overlay's blend factors (the pistol aim direction, play54)
        static uint32_t s_aimAlias = 0, s_aimLines = 0; static float s_aim[sdk::avatar::kOvBlends] = {};
        bool moved = a.ovAlias != s_aimAlias;
        for (int i = 0; i < a.ovBlendN && !moved; ++i) moved = fabsf(a.ovBlends[i] - s_aim[i]) > 0.05f;
        if (moved && s_aimLines < 3000) {
            ++s_aimLines; s_aimAlias = a.ovAlias;
            for (int i = 0; i < sdk::avatar::kOvBlends; ++i) s_aim[i] = i < a.ovBlendN ? a.ovBlends[i] : 0.0f;
            LOGI("[Aim] self ov=%08X ch=%u ly=%d blends %u of %u: %.3f %.3f %.3f %.3f | primary %08X (0,0) %.3f %.3f %.3f %.3f host %llu us\n", a.ovAlias, a.ovChannel, a.ovLayer, a.ovBlendN,
                 a.ovBlendTotal, s_aim[0], s_aim[1], s_aim[2], s_aim[3], a.alias, a.blendCount > 0 ? a.blends[0] : 0.0f, a.blendCount > 1 ? a.blends[1] : 0.0f,
                 a.blendCount > 2 ? a.blends[2] : 0.0f, a.blendCount > 3 ? a.blends[3] : 0.0f, (unsigned long long)net::HostNowUs());
        }
    }
    if (net::LivePeers() > 0) {
        if (captured) {
            uint8_t body[net::kMaxDatagram - net::kHeaderBytes];
            net::Writer w(body, sizeof(body));
            const size_t off = net::BeginState(w, net::HostNowUs());
            net::Record pr, ar;
            pr.netId = ar.netId = avatarwire::AvatarId(net::SelfId());
            avatarwire::EncodePose(p, pr);
            avatarwire::EncodeAnim(a, ar);
            const bool ok = net::AddRecord(w, pr) && net::AddRecord(w, ar);
            net::EndCount(w, off, 2);
            if (ok && net::SendState(body, w.size())) ++g_tx; else ++g_txFail;
        } else {
            ++g_noCapture;
        }
    }
    if (Cfg().puppetGear >= 2 && net::LivePeers() > 0) GearSend(nowUs);
    const uint64_t hostNow = net::HostNowUs();
    g_swapHold = SwapHold(nowUs);
    if (Cfg().avatar >= 2) for (uint8_t id = 0; id < net::kMaxPeers; ++id) TickRemote(id, g_remote[id], hostNow);
    // S-foot inputs (tools/foot_metrics.py), 10 Hz, host time: our own position, and each puppet's target and actual.
    if (net::LivePeers() > 0 && nowUs - g_lastPoseLogUs >= 100000) {
        g_lastPoseLogUs = nowUs;
        if (captured) LOGI("[Pose] self t=%llu pos=%.3f,%.3f,%.3f ctx=%d alias=%08X ratio=%.3f\n", (unsigned long long)hostNow, p.pos[0],
                           p.pos[1], p.pos[2], p.contextId, a.alias, a.ratio);
        for (uint8_t id = 0; id < net::kMaxPeers; ++id) {
            const Remote& v = g_remote[id];
            if (!v.ent || !v.drive.applies) continue;   // actual is only known after the first apply
            float ap[3] = {}; int64_t at = 0;
            for (int tries = 0; tries < 4; ++tries) {   // the own update's last apply (seqlock)
                const uint32_t q = v.appSeq.load(std::memory_order_acquire);
                if (q & 1) continue;
                ap[0] = v.appPos[0]; ap[1] = v.appPos[1]; ap[2] = v.appPos[2]; at = v.appT;
                std::atomic_thread_fence(std::memory_order_acquire);
                if (v.appSeq.load(std::memory_order_relaxed) == q) break;
                at = 0;
            }
            LOGI("[Pose] pup peer=%u t=%llu target=%.3f,%.3f,%.3f actual=%.3f,%.3f,%.3f ctx=%d rx=%08X applied=%.3f,%.3f,%.3f at=%lld cur=%08X cr=%.3f\n", id,
                 (unsigned long long)hostNow, v.target[0], v.target[1], v.target[2], v.drive.actual[0], v.drive.actual[1], v.drive.actual[2],
                 v.ctx, v.lastAlias, ap[0], ap[1], ap[2], (long long)at, v.drive.curAlias, v.drive.curRatio);   // rx: 3E S-assassin; applied / at: S-freerun
        }
    }
    // The puppet's own update can go silent while its plan is still published (S-combat run 3, 2026-11-29: applies
    // stopped ~15 s after a fight-mode episode; the engine no longer updated that Human). Say when, once per episode.
    for (uint8_t id = 0; id < net::kMaxPeers; ++id) {
        Remote& v = g_remote[id];
        if (!v.ent) { v.stallApplies = 0; v.stallSinceUs = 0; v.stallLogged = false; continue; }
        if (v.drive.applies != v.stallApplies) { v.stallApplies = v.drive.applies; v.stallSinceUs = nowUs; v.stallLogged = false; }
        else if (v.stallSinceUs && !v.stallLogged && nowUs - v.stallSinceUs > 2000000) {
            v.stallLogged = true;
            LOGW("[Avatar] puppet of peer %u: its own update is silent for 2 s (applies %u, fightWant %d, bhvState %d, "
                 "bhvToggles %u, fightFrames %u; human+4 %08X behaviour+4 %08X; world gen %u, spawned in %u)\n", id, v.drive.applies, v.fightWant.load(), v.drive.bhvState,
                 v.drive.bhvToggles, v.drive.fightFrames, mem::ReadOr<uint32_t>((uintptr_t)v.human.load() + 4, 0),
                 v.drive.bhv ? mem::ReadOr<uint32_t>((uintptr_t)v.drive.bhv + 4, 0) : 0u, tick::WorldGen(), v.gen);
        }
    }
    if (nowUs - g_lastStatsUs < 5000000) return;
    g_lastStatsUs = nowUs;
    bool any = false;
    for (uint8_t id = 0; id < net::kMaxPeers; ++id) {
        Remote& v = g_remote[id];
        if (!v.have && !v.ent) continue;
        any = true;
        LOGI("[Stats] avatar peer=%u poses=%u anims=%u aliasChanges=%u alias=%08X world=%d puppet=%p spawns=%u spawnFails=%u "
             "despawns=%u applies=%u aliasSet=%u blendFixes=%u keyRejects=%u how hold/lin/spl/step/ext=%u/%u/%u/%u/%u "
             "tx=%u txFail=%u noCapture=%u decodeFail=%u fightWant=%d bhvToggles=%u fightFrames=%u forgets=%u gen=%u farDrops=%u nav start/tick/skip=%u/%u/%u ov set/whole/rej/stop/ctrls/blend/allBlend=%u/%u/%u/%u/%u/%u/%u lerps=%u retargets=%u took=%u\n", id, v.poseN, v.animRx,
             v.aliasChanges, v.lastAlias, g_localWorld && v.worldId == g_localWorld ? 1 : 0, v.ent, v.spawns, v.spawnFails,
             v.despawns, v.drive.applies, v.drive.aliasSet, v.drive.blendFixes, v.drive.keyRejects, v.how[1], v.how[2],
             v.how[3], v.how[4], v.how[5], g_tx, g_txFail, g_noCapture, g_decodeFail, v.fightWant.load(), v.drive.bhvToggles,
             v.drive.fightFrames, v.forgets, v.gen, v.farDrops, v.drive.navStarts, v.drive.navTicks, v.drive.navSkips,
             v.drive.ovSets, v.drive.ovWhole, v.drive.ovKeyRejects, v.drive.ovStops, v.drive.ovStopCtrls, v.drive.ovBlendWrites, v.drive.allBlendWrites, v.blendLerps, v.drive.retargets, v.drive.retargetTook);
        if (Cfg().puppetGear && v.ent) {   // S-gear oracle: every clone within ~1.5 m of the body it rides
            float worst = 0.0f; int live = 0;
            const float px = mem::ReadOr<float>((uintptr_t)v.ent + 0x40, 0.0f), py = mem::ReadOr<float>((uintptr_t)v.ent + 0x44, 0.0f),
                        pz = mem::ReadOr<float>((uintptr_t)v.ent + 0x48, 0.0f);
            for (int k = 0; k < v.gear.n; ++k) {
                float c[3];
                if (!v.gear.clone[k] || !mem::Read((const void*)((uintptr_t)v.gear.clone[k] + 0x40), c, sizeof(c))) continue;
                ++live; worst = fmaxf(worst, sqrtf((c[0] - px) * (c[0] - px) + (c[1] - py) * (c[1] - py) + (c[2] - pz) * (c[2] - pz)));
            }
            LOGI("[Stats] gear peer=%u clones=%d live=%d drives=%u misses=%u maxDistFromBody=%.2f m stream tx=%u selfChanges=%u "
                 "rx=%u changes=%u applies=%u unmatched=%u\n", id, v.gear.n, live, v.gearDrives, v.gearMisses, worst, g_wornTx,
                 g_wornSelfChanges, v.wornRx, v.wornChanges, v.wornApplies, v.wornUnmatched);
        }
        if (v.ent) {   // differential state for the own-update stall (S-combat: ~30 s after the host's fight starts)
            void* hu = v.human.load();
            uint16_t pp[6] = {};
            const bool havePath = hu && sdk::combat::fight::Path(hu, pp);
            // human+4 is a raw word, not a flag word: it read human - 0xA0 and human + 0x1050 in runs 8-9 (the AI Human is
            // not a Component); entity+4 is the entity's ManagedObject flags dword.
            LOGI("[Stats] avatar-state peer=%u human=%p human+4 %08X entity+4 %08X +8 %08X hg %08X path %s%u/%u/%u/%u/%u/%u "
                 "local path %u/%u/%u\n", id, hu, hu ? mem::ReadOr<uint32_t>((uintptr_t)hu + 4, 0) : 0u,
                 mem::ReadOr<uint32_t>((uintptr_t)v.ent + 4, 0), mem::ReadOr<uint32_t>((uintptr_t)v.ent + 8, 0),
                 hu ? mem::ReadOr<uint32_t>((uintptr_t)hu + 0x720, 0) : 0u, havePath ? "" : "(unread) ", pp[0], pp[1], pp[2],
                 pp[3], pp[4], pp[5], g_localPath[0], g_localPath[2], g_localPath[4]);
        }
        v.poseN = v.animRx = v.aliasChanges = 0;
        memset(v.how, 0, sizeof(v.how));
        for (int c = 0; c < 32; ++c) {
            sdk::puppet::DriveState::Match q = v.drive.match[c];
            if (!q.frames) continue;
            v.drive.match[c] = {};
            const uint32_t scored = q.frames - q.rxZero;
            LOGI("[ActMatch] mode=actions ctx=%d frames=%u match=%u/%u (%.1f%%) rxZero=%u kept=%u/%u (%.1f%%) peer=%u rxNone=%u\n", c,
                 q.frames, q.match, scored, scored ? 100.0 * q.match / scored : 0.0, q.rxZero, q.kept, q.keptScored,
                 q.keptScored ? 100.0 * q.kept / q.keptScored : 0.0, id, q.rxNone);
        }
    }
    if (!any) LOGI("[Stats] avatar peers=0 tx=%u txFail=%u noCapture=%u decodeFail=%u\n", g_tx, g_txFail, g_noCapture, g_decodeFail);
    g_tx = g_txFail = g_noCapture = 0;
    if (sdk::player::buildlock::Installed()) {
        const sdk::player::buildlock::Stats b = sdk::player::buildlock::GetStats();
        LOGI("[Stats] buildlock ours=%u busy=%u engineWaits=%u engineWaitMaxUs=%u engineOverlap=%u ctxCleared=%u ctxWasSet=%u\n",
             b.ourBegins, b.ourBusy, b.engineWaits, b.engineWaitMaxUs, b.engineOverlap, b.ctxCleared, b.ctxWasSet);
    }
}

}  // namespace

void* PuppetEntity(unsigned char peer) {   // review 2026-12-05 (S1): between a reload and the tick's Forget the pointer is stale
    void* p = peer < net::kMaxPeers ? g_puppetPub[peer].load(std::memory_order_acquire) : nullptr;
    return p && sdk::entity::Alive(p) ? p : nullptr;   // pure reads (any thread)
}
unsigned DeckSeq(unsigned char peer) { return peer < net::kMaxPeers ? g_remote[peer].deckSeq.load(std::memory_order_acquire) : 0u; }
uint64_t DeckAppliedUs(unsigned char peer) { return peer < net::kMaxPeers ? g_remote[peer].deckAppliedUs.load(std::memory_order_acquire) : 0; }
void* PuppetHuman(unsigned char peer) { return peer < net::kMaxPeers ? g_remote[peer].human.load(std::memory_order_acquire) : nullptr; }
void  SetPuppetFight(unsigned char peer, bool on) { if (peer < net::kMaxPeers) g_remote[peer].fightWant.store(on ? 1 : 0, std::memory_order_release); }
int   PuppetBhv(unsigned char peer) { return peer < net::kMaxPeers ? g_remote[peer].bhvSeen.load(std::memory_order_acquire) : -1; }
void  SetPuppetHook(PuppetHook fn) { g_puppetHook.store(fn, std::memory_order_release); }

bool LocalPos(float out[3]) { if (!g_localHave) return false; memcpy(out, g_localPos, sizeof(g_localPos)); return true; }

bool PeerPos(unsigned char peer, float out[3]) {
    if (peer >= net::kMaxPeers || !g_remote[peer].have) return false;
    const interp::Snap* s = g_remote[peer].poses.Newest();
    if (!s) return false;
    memcpy(out, s->pose.pos, sizeof(s->pose.pos));
    return true;
}

int LocalContext() { return g_localCtx; }

unsigned long long LocalWorld() { return g_localWorld; }

bool PeerWorld(unsigned char peer, unsigned long long* worldId) {
    if (peer >= net::kMaxPeers || !g_remote[peer].have) return false;
    *worldId = g_remote[peer].worldId;
    return true;
}

bool PeerStand(unsigned char peer, float pos[3], float facing[2], int* ctx, bool* aboard) {
    if (peer >= net::kMaxPeers) return false;
    const Remote& v = g_remote[peer];
    if (!v.have || !v.ent || v.gen != tick::WorldGen() || !g_localWorld || v.worldId != g_localWorld) return false;
    memcpy(pos, v.target, sizeof(v.target));
    facing[0] = v.facing[0]; facing[1] = v.facing[1];
    *ctx = v.ctx; *aboard = v.aboard;
    return true;
}

void Init() {
    const int mode = Cfg().avatar;
    if (!mode) { LOGI("[Avatar] off ([Coop] Avatar=0)\n"); return; }
    net::OnRecordKind(wire::kAvatarPose, &OnPose);
    net::OnRecordKind(wire::kAvatarAnim, &OnAnim);
    net::OnRecordKind(wire::kAvatarGear, &OnGear);
    tick::Register("avatar", 300, &Tick);
    if (mode >= 2) {
        if (!sdk::puppet::InstallPadGuard()) { LOGE("[Avatar] pad guard refused - no puppet (stream only)\n"); return; }
        if (Cfg().buildLock) LOGI("[Avatar] build lock %s\n", sdk::player::buildlock::Install() ? "on" : "REFUSED (puppet builds unguarded)");
        tick::RegisterOwnUpdate("avatar-puppet", &OwnUpdate);
    }
    LOGI("[Avatar] on: %s (PuppetDelayMs %d)\n", mode >= 2 ? "stream + puppet" : "stream only", Cfg().puppetDelayMs);
}

}  // namespace v2::avatar

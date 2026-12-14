// sync/combat (docs/v2/design/phase3-combat.md 3c), host side: the guest's body (its puppet here) takes part in the
// host's fights.
//  - Sight: at the engine's three "who is the player?" sites a guard is told about the puppet instead of the host's
//    player when the puppet is nearer (v1 GuardSeesPuppet Choose, guard_sight.cpp:275-333: per observer, switch only
//    when the other body is 3 m nearer and the choice is 2 s old; mode 2 keeps the puppet when the detection reaction
//    was created for it, v1 DetectKeepTarget tpl 1).
//  - Alert: when a guest hit on a guard is applied here (sync/guards), the puppet raises the alarm at most once a
//    second: stimuli 8 (sight) and 257 (fight trigger) to the listeners in range, and 257 straight to the victim while
//    it lives (v1 PuppetAlertOnHit + PostFightStim; conflict-gate s6: 8 + 257 from the puppet gave 7 conflicts and
//    13 guard hits on it).
//  - Oracle counts (S-combat): the FightDamageEvents the engine posts to the puppet (engine/fight, read-only, installed
//    with Guards=1 even when Combat=0, as the negative control). An engagement starts at a guest hit after 10 s with no
//    FDE on the puppet; it is engaged at the first FDE after that (engageMs), or missed after 15 s.
//  - Fight intents (v1 FightIntents + PuppetFightStim, phase1.cpp:11906-11980 and 12761-12870; S-combat run 2 of
//    2026-11-29: stimuli alone gave 0 FDEs on the puppet, because the conflict starter needs both bodies' fight team
//    and a body has one only inside a fight, conflict-gate s1/s2). The guest sends its own fight enter / attack / exit
//    with the guard it fights; the host puts the puppet in fight mode (behaviour on, sync/avatar) and replays the op on
//    the puppet's own update through its IHumanGround (engine/fight), one op per frame (v1: a Do takes effect the next
//    frame), then posts 257 from the puppet to that guard, and again every second while the puppet fights.
#include "combat.h"
#include "avatar.h"
#include "guards.h"
#include "kinds.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/spsc.h"
#include "../core/tick.h"
#include "../sdk/combat.h"
#include "../sdk/ai.h"
#include "../sdk/entity.h"
#include "../sdk/world.h"
#include "../net/net.h"

#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>

namespace v2::combat {
namespace {

// ---- sight (engine threads) ----------------------------------------------------------------------------------------
struct Slot { uintptr_t obs; int puppet; uint64_t sinceMs, seenMs; uint32_t gen; };   // gen: tick::WorldGen (a reload frees observers)
constexpr int kSlots = 256;
Slot    g_tab[kSlots];
SRWLOCK g_lock = SRWLOCK_INIT;
std::atomic<uint32_t> g_calls[3], g_picks{0}, g_switches{0}, g_kept{0};

bool Pos(const void* e, float* p) { return sdk::combat::stim::EntityPos(e, p); }
uint32_t WorldOf(const void* e) { return sdk::combat::stim::EntityWorld(e); }
float D2(const float* a, const float* b) { const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2]; return dx * dx + dy * dy + dz * dz; }

void* __cdecl Choose(void* obs, void* player, int mode, void* los) {
    if (mode >= 0 && mode < 3) g_calls[mode].fetch_add(1, std::memory_order_relaxed);
    void* pup = avatar::PuppetEntity(1);   // two players: the guest's avatar is peer 1's puppet on the host
    if (!net::IsHost() || !obs || !player || !pup || pup == obs || WorldOf(pup) != WorldOf(player)) return player;
    const uint64_t nowMs = GetTickCount64();
    const uint32_t gen = tick::WorldGen();
    if (mode == 2 && los) {   // the detection reaction was created for the puppet: detect the puppet
        if (sdk::combat::stim::DetectTarget(los) == pup) {
            g_kept.fetch_add(1, std::memory_order_relaxed); g_picks.fetch_add(1, std::memory_order_relaxed);
            return pup;
        }
    }
    float po[3], pp[3], pq[3];
    if (!Pos(obs, po) || !Pos(player, pp) || !Pos(pup, pq)) return player;
    AcquireSRWLockExclusive(&g_lock);
    int slot = -1, freeSlot = -1;
    for (int i = 0; i < kSlots; ++i) {
        if (g_tab[i].obs == (uintptr_t)obs && g_tab[i].gen == gen) { slot = i; break; }
        if (freeSlot < 0 && (g_tab[i].obs == 0 || g_tab[i].gen != gen || nowMs - g_tab[i].seenMs > 60000)) freeSlot = i;
    }
    int pick = slot >= 0 ? g_tab[slot].puppet : 0;
    if (mode != 2) {
        const float dp = D2(po, pp), dq = D2(po, pq);
        if (slot < 0) {
            pick = dq < dp ? 1 : 0;
            slot = freeSlot;
            if (slot >= 0) { g_tab[slot] = Slot{ (uintptr_t)obs, pick, nowMs, nowMs, gen }; }
        } else if (mode == 1 && nowMs - g_tab[slot].sinceMs >= 2000) {
            const float sp = sqrtf(dp), sq = sqrtf(dq);
            const int want = pick ? (sp + 3.0f < sq ? 0 : 1) : (sq + 3.0f < sp ? 1 : 0);
            if (want != pick) { pick = want; g_tab[slot].puppet = pick; g_tab[slot].sinceMs = nowMs; g_switches.fetch_add(1, std::memory_order_relaxed); }
        }
    }
    if (slot >= 0 && g_tab[slot].obs == (uintptr_t)obs) g_tab[slot].seenMs = nowMs;
    ReleaseSRWLockExclusive(&g_lock);
    if (pick) { g_picks.fetch_add(1, std::memory_order_relaxed); return pup; }
    return player;
}

// ---- alert (game tick) ---------------------------------------------------------------------------------------------
uint64_t g_lastAlertUs = 0, g_lastStatsUs = 0;
uint32_t g_alerts = 0, g_receivers = 0, g_direct = 0, g_noPuppet = 0, g_guestHits = 0;
// engagements (clock::NowUs)
uint32_t g_fdeSeen = 0, g_engages = 0, g_missed = 0, g_engLastMs = 0, g_engMaxMs = 0;
uint64_t g_lastFdeUs = 0, g_engT0 = 0;
bool     g_pending = false;

void ArmEngage(uint64_t now) {   // a guest provocation: time the first FDE on the puppet from here
    if (!g_pending && now - g_lastFdeUs > 10000000) { g_pending = true; g_engT0 = now; sdk::combat::fight::ArmFirst(0); }
}

// ---- fight intents -------------------------------------------------------------------------------------------------
enum : uint8_t { kEnter = 1, kAttack = 2, kExit = 3 };
const char* OpName(uint8_t op) { return op == kEnter ? "enter" : op == kAttack ? "attack" : op == kExit ? "exit" : "?"; }

// guest (game tick): our own player's fight transitions
bool     gs_inFight = false, gs_attack = false;
uint32_t gs_target = 0, g_fiTx[4] = {}, g_fiNoTarget = 0;

void SendIntent(uint8_t op, uint32_t netId) {
    net::Event e; e.type = wire::kFightIntent; e.netId = netId; e.data[0] = op; e.len = 1;
    const bool ok = net::PostEvent(0, e);
    ++g_fiTx[op];
    LOGI("[FI] tx %s guard=%08X ok=%d\n", OpName(op), netId, ok ? 1 : 0);
}

void GuestFightTick() {
    void* me = tick::PlayerHuman();
    uint16_t p[6];
    if (!me || !sdk::combat::fight::Path(me, p)) return;
    const bool inFight = p[2] == sdk::combat::fight::kPathFight, attack = inFight && p[4] == sdk::combat::fight::kPathAttack;
    if (inFight) {
        const uint32_t t = guards::NetIdOfBody(sdk::combat::fight::FocusTarget(me));
        if (t && t != gs_target && gs_inFight) SendIntent(kEnter, t);   // a new opponent in the same fight: re-target
        if (t) gs_target = t;
    }
    if (inFight && !gs_inFight) { if (gs_target) SendIntent(kEnter, gs_target); else ++g_fiNoTarget; }
    if (attack && !gs_attack && gs_target) SendIntent(kAttack, gs_target);
    if (!inFight && gs_inFight) { SendIntent(kExit, 0); gs_target = 0; }
    if (inFight && !gs_inFight && !gs_target) return;   // enter again on a later frame, once the focus is a bound copy
    gs_inFight = inFight; gs_attack = attack;
}

// ---- the guest's pistol shots (owner's tip 2026-11-29: a shot draws the guards nearby) -----------------------------
// Guest: the hit watch counts the broadcast templates id 48 the engine posts to our own player when it fires (engine/fight
// HitCounts.loud, slot 1); each new shot becomes kGuestLoud, at most one per 250 ms. Host: the guest's body broadcasts
// 48 and 49 to the listeners in range, as v1's measured run did (player-stimuli 2026-11-13 mode 2: guards then sent
// sight 8 and 95 about it and the engine enlisted it in the fight).
uint32_t gs_loudSeen = 0, g_loudTx = 0, g_loudRx = 0, g_loudRecv = 0;
uint64_t gs_loudNextUs = 0;

void GuestLoudTick(uint64_t now) {
    const uint32_t loud = sdk::combat::fight::Counts(1).loud;   // slot 1 = our own player (Watch in Tick)
    if (loud == gs_loudSeen || now < gs_loudNextUs) return;
    const uint32_t n = loud - gs_loudSeen;
    gs_loudSeen = loud; gs_loudNextUs = now + 250000;
    net::Event e; e.type = wire::kGuestLoud; e.netId = 0;
    const uint32_t fl = sdk::combat::fight::Counts(1).loudFlags;   // 0x10000 | the real template's u16 +0x14
    net::Writer w(e.data, sizeof(e.data)); w.U32(loud); w.U32(fl); e.len = (uint8_t)w.size();
    const bool ok = net::PostEvent(0, e);
    ++g_loudTx;
    LOGI("[Loud] tx shots=%u (+%u) ok=%d template +0x14 %s%04X\n", loud, n, ok ? 1 : 0, (fl & 0x10000u) ? "" : "(none) ",
         fl & 0xFFFFu);
}

void OnGuestLoud(const net::InEvent& e) {   // game tick
    if (!net::IsHost() || !Cfg().combat || e.peer != 1) return;
    ++g_loudRx;
    void* pup = avatar::PuppetEntity(1);
    if (!pup) { ++g_noPuppet; return; }
    net::Reader rd(e.ev.data, e.ev.len); (void)rd.U32(); const uint32_t fl = rd.U32();
    const int flags = rd.ok() && (fl & 0x10000u) ? (int)(fl & 0xFFFFu) : -1;   // the guest's real shot template flags
    const int r48 = sdk::combat::stim::Broadcast(pup, 48, 64, true, flags), r49 = sdk::combat::stim::Broadcast(pup, 49, 64, true, flags);
    g_loudRecv += (uint32_t)(r48 + r49);
    ArmEngage(clock::NowUs());
    if (g_loudRx <= 40) LOGI("[Loud] rx: the guest fired; 48 to %d listeners, 49 to %d (flags %d)\n", r48, r49, flags);
}

// host: the tick resolves the guard, the puppet's own update applies
struct FiOp { uint8_t op; void* body; uint64_t rxUs; uint32_t gen; uint32_t handle; };   // handle: body's own (npc::StillIs)   // gen: body was resolved in that world generation
Spsc<FiOp, 32> g_fiq;
uint32_t g_fiRx[4] = {}, g_fiUnresolved = 0, g_fiDropped = 0;
std::atomic<uint32_t> g_fiStale{0};   // ops dropped because the world was reloaded after they were resolved
std::atomic<uint32_t> g_fiApplied[4], g_fiFailed[4], g_fiBhvTimeout{0}, g_pfsPosted{0}, g_pfsTries{0};
std::atomic<int> g_pupFight{0};

void OnFightIntent(const net::InEvent& e) {   // game tick
    if (!net::IsHost() || !Cfg().combat || e.peer != 1 || e.ev.len < 1) return;   // two players: the guest is peer 1
    const uint8_t op = e.ev.data[0];
    if (op < kEnter || op > kExit) return;
    ++g_fiRx[op];
    void* body = op == kExit ? nullptr : guards::HostBody(e.ev.netId);
    if (op != kExit && !body) {
        ++g_fiUnresolved;
        char why[192]; guards::DescribeHost(e.ev.netId, why, sizeof(why));
        LOGW("[FI] rx %s guard=%08X: no live host guard (%s)\n", OpName(op), e.ev.netId, why);
        return;
    }
    if (!g_fiq.Push(FiOp{ op, body, clock::NowUs(), tick::WorldGen(), sdk::entity::HandleOf(body) })) { ++g_fiDropped; return; }
    if (op != kExit) ArmEngage(clock::NowUs());
    LOGI("[FI] rx %s guard=%08X body=%p\n", OpName(op), e.ev.netId, body);
}

// the puppet's own update
void*    gp_pfsTarget = nullptr;
uint64_t gp_pfsNextUs = 0, gp_lastInFightUs = 0, gp_enterUs = 0;
uint32_t gp_gen = 0;   // the world generation gp_pfsTarget belongs to
uint32_t gp_pfsHandle = 0;   // gp_pfsTarget's own handle (npc::StillIs before every repost)
constexpr uint64_t kMinFightUs = 12000000;   // a replayed fight lasts at least this long on the puppet (run 19)

void Pfs(void* pup, void* guard, const char* why) {   // v1 PfsPost: 257 from the puppet entity to the guard
    g_pfsTries.fetch_add(1, std::memory_order_relaxed);
    const bool ok = sdk::combat::stim::PostStim(pup, guard, 257);
    if (ok) g_pfsPosted.fetch_add(1, std::memory_order_relaxed);
    gp_pfsNextUs = clock::NowUs() + 1000000;   // v1 PuppetFightStimMs 1000
    if (g_pfsTries.load(std::memory_order_relaxed) <= 40) LOGI("[PFS] %s guard=%p posted=%d\n", why, guard, ok ? 1 : 0);
}

void PuppetOwnUpdate(void* human) {
    if (!human || human != avatar::PuppetHuman(1)) return;
    void* pup = avatar::PuppetEntity(1);
    if (!pup) return;
    const uint64_t now = clock::NowUs();
    const uint32_t gen = tick::WorldGen();
    if (gp_gen != gen) { gp_gen = gen; gp_pfsTarget = nullptr; gp_enterUs = gp_lastInFightUs = 0; }   // a reload freed them
    while (FiOp* f = g_fiq.Front()) {   // ops resolved before a reload, or whose guard the engine freed since, name freed bodies
        if (f->gen == gen && (f->op == kExit || sdk::entity::StillIs(f->handle, f->body))) break;
        g_fiStale.fetch_add(1, std::memory_order_relaxed);
        g_fiq.Pop();
    }
    uint16_t p[6] = {};
    const bool inFight = sdk::combat::fight::Path(human, p) && p[2] == sdk::combat::fight::kPathFight;
    if (inFight) gp_lastInFightUs = now;
    if (FiOp* f = g_fiq.Front()) {
        if (f->op == kEnter) {
            avatar::SetPuppetFight(1, true);
            if (avatar::PuppetBhv(1) == 1) {   // fight mode settled: the action copy is paused
                const bool ok = sdk::combat::fight::EnterFight(human, f->body);
                (ok ? g_fiApplied : g_fiFailed)[kEnter].fetch_add(1, std::memory_order_relaxed);
                LOGI("[FI] apply enter body=%p ok=%d puppet path before %u/%u/%u/%u/%u/%u\n", f->body, ok ? 1 : 0, p[0], p[1],
                     p[2], p[3], p[4], p[5]);
                if (!ok) {
                    uint32_t d[6];
                    const int step = sdk::combat::fight::Diagnose(human, f->body, d);
                    LOGW("[FI] enter failed at step %d: hg=%08X vt=%08X/%08X fsm=%08X path=%08X targetHandle=%08X (0 = CanEnterFight "
                         "said no)\n", step, d[0], d[1], d[2], d[3], d[4], d[5]);
                }
                if (ok) { gp_pfsTarget = f->body; gp_pfsHandle = f->handle; gp_enterUs = now; Pfs(pup, f->body, "enter"); }
                g_fiq.Pop();
            } else if (now - f->rxUs > 2000000) {
                g_fiBhvTimeout.fetch_add(1, std::memory_order_relaxed);
                LOGW("[FI] apply enter: the puppet's behaviour did not come on within 2 s (bhv %d)\n", avatar::PuppetBhv(1));
                g_fiq.Pop();
            }
        } else if (f->op == kAttack) {
            if (inFight) {
                const uint32_t rd = sdk::combat::fight::Combo(human, f->body);
                g_fiApplied[kAttack].fetch_add(1, std::memory_order_relaxed);
                LOGI("[FI] apply attack body=%p do=%08X path %u/%u/%u/%u/%u/%u\n", f->body, rd, p[0], p[1], p[2], p[3], p[4], p[5]);
                gp_pfsTarget = f->body; gp_pfsHandle = f->handle; Pfs(pup, f->body, "attack");
            } else {
                g_fiFailed[kAttack].fetch_add(1, std::memory_order_relaxed);
            }
            g_fiq.Pop();
        } else if (inFight && gp_enterUs && now - gp_enterUs < kMinFightUs) {
            // Hold the fight (run 19: the guest's own fight ended 1 s after its enter, since a bound copy never fights
            // back; v1's pass had its puppet fighting 75 s, and its guard started the conflict on the 2nd 257 post).
            // The exit waits in the queue; the reposts below go on meanwhile.
        } else {
            const bool ok = inFight && sdk::combat::fight::ExitFight(human);
            (ok ? g_fiApplied : g_fiFailed)[kExit].fetch_add(1, std::memory_order_relaxed);
            LOGI("[FI] apply exit ok=%d path %u/%u/%u/%u/%u/%u\n", ok ? 1 : 0, p[0], p[1], p[2], p[3], p[4], p[5]);
            gp_pfsTarget = nullptr;
            g_fiq.Pop();
        }
    }
    // The fight ended on the puppet (by the exit or by itself): back to the action copy after 1 s out of the fight.
    if (!g_fiq.Front() && !inFight && now - gp_lastInFightUs > 1000000 && now - gp_enterUs > 1000000) {
        avatar::SetPuppetFight(1, false);
        gp_pfsTarget = nullptr;
    }
    if (gp_pfsTarget && !sdk::entity::StillIs(gp_pfsHandle, gp_pfsTarget)) gp_pfsTarget = nullptr;   // freed since
    if (gp_pfsTarget && inFight && now >= gp_pfsNextUs) Pfs(pup, gp_pfsTarget, "repost");   // v1 PFS repost
    static uint64_t s_pathLogUs = 0;   // the puppet's path around a fight, 1/s (run 3: its updates stopped ~15 s after one)
    if (gp_enterUs && now - gp_lastInFightUs < 20000000 && now - s_pathLogUs >= 1000000) {
        s_pathLogUs = now;
        LOGI("[FI] puppet path %u/%u/%u/%u/%u/%u bhv %d\n", p[0], p[1], p[2], p[3], p[4], p[5], avatar::PuppetBhv(1));
    }
    g_pupFight.store(inFight ? 1 : 0, std::memory_order_relaxed);
}

void Tick(void*, uint64_t) {
    const uint64_t now = clock::NowUs();
    if (Cfg().combat && !net::IsHost()) { GuestFightTick(); GuestLoudTick(now); }
    sdk::combat::fight::Watch(0, net::IsHost() ? avatar::PuppetEntity(1) : nullptr);
    sdk::combat::fight::Watch(1, sdk::world::LocalPlayerEntity());   // the context control: is anyone here fighting at all?
    const sdk::combat::fight::HitCounts hc = sdk::combat::fight::Counts(0);
    if (hc.fde != g_fdeSeen) { g_fdeSeen = hc.fde; g_lastFdeUs = now; }
    if (g_pending && hc.firstFdeUs >= g_engT0) {
        g_engLastMs = (uint32_t)((hc.firstFdeUs - g_engT0) / 1000);
        if (g_engLastMs > g_engMaxMs) g_engMaxMs = g_engLastMs;
        ++g_engages; g_pending = false;
        LOGI("[Combat] engaged %u ms after the guest hit\n", g_engLastMs);
    } else if (g_pending && now - g_engT0 > 15000000) {
        ++g_missed; g_pending = false;
        LOGW("[Combat] no guard engaged the guest's body within 15 s of its hit\n");
    }
    // Whom the guards beside the guest's body fight (S-combat runs 8-9: the puppet fought natively ~40 s, no guard hit it,
    // and the host's own provocation then drew nothing either). Every 2 s while one of them, or the puppet, is in a fight:
    // up to 4 bodies within 12 m with their path and fight focus (puppet / host / other / -). Reads only.
    // Run 10: their focus named the puppet while they stood idle; both arms now log it, also outside fights (every 5 s),
    // to see when it is set.
    static uint64_t s_nearUs = 0, s_nearQuietUs = 0;
    static uint32_t s_nearLogs = 0;
    if (net::IsHost() && s_nearLogs < 300 && now - s_nearUs >= 2000000) {
        s_nearUs = now;
        void* pup = avatar::PuppetEntity(1);
        float pq[3];
        if (pup && sdk::combat::stim::EntityPos(pup, pq)) {
            static sdk::ai::Body bodies[64];
            const int n = sdk::ai::Bodies(pq, 12.0f, bodies, 64);
            for (int i = 1; i < n; ++i) {   // nearest first (run 18: the soldier 3 m away was not among the 4 shown)
                const sdk::ai::Body b = bodies[i];
                const float d = D2(b.pos, pq);
                int j = i - 1;
                while (j >= 0 && D2(bodies[j].pos, pq) > d) { bodies[j + 1] = bodies[j]; --j; }
                bodies[j + 1] = b;
            }
            void* me = sdk::world::LocalPlayerEntity();
            char line[640]; int len = 0, shown = 0, fighting = 0;
            line[0] = 0;
            for (int i = 0; i < n && shown < 4; ++i) {
                if (bodies[i].ent == pup) continue;
                void* hu = sdk::entity::HumanOf(bodies[i].ent);
                uint16_t gp[6] = {};
                if (!hu || !sdk::combat::fight::Path(hu, gp)) continue;
                void* f = sdk::combat::fight::FocusTarget(hu);
                const char* who = !f ? "-" : f == pup ? "puppet" : f == me ? "host" : "other";
                if (gp[2] == sdk::combat::fight::kPathFight) ++fighting;
                const float d = sqrtf(D2(bodies[i].pos, pq));
                const int w = snprintf(line + len, sizeof(line) - len, " %p@%.1fm path %u/%u/%u/%u/%u/%u focus=%s;", bodies[i].ent,
                                       d, gp[0], gp[1], gp[2], gp[3], gp[4], gp[5], who);
                if (w > 0 && len + w < (int)sizeof(line)) len += w;
                ++shown;
            }
            if (shown && (fighting || g_pupFight.load(std::memory_order_relaxed) || now - s_nearQuietUs >= 5000000)) {
                if (!fighting && !g_pupFight.load(std::memory_order_relaxed)) s_nearQuietUs = now;
                ++s_nearLogs;
                LOGI("[Combat] near the puppet (%d bodies within 12 m, %d in a fight, puppet fight %d):%s\n", n, fighting,
                     g_pupFight.load(std::memory_order_relaxed), line);
            }
        }
    }
    if (now - g_lastStatsUs < 5000000) return;
    g_lastStatsUs = now;
    if (!net::IsHost()) {
        if (Cfg().combat)
        {   // who hits our own player here (runs 16-19: the guest died twice to local bodies): a bound copy or not
            const sdk::combat::fight::HitCounts me = sdk::combat::fight::Counts(1);
            void* la = sdk::combat::fight::LastAttacker(1);
            LOGI("[Stats] combat guest fi tx enter/attack/exit=%u/%u/%u noTargetFrames=%u inFight=%d loud tx=%u shots=%u | "
                 "playerFde=%u playerHits=%u attackers=%u last=%p (copy %08X)\n", g_fiTx[kEnter], g_fiTx[kAttack], g_fiTx[kExit],
                 g_fiNoTarget, gs_inFight ? 1 : 0, g_loudTx, gs_loudSeen, me.fde, me.hits, me.attackers, la,
                 guards::NetIdOfBody(la));
        }
        return;
    }
    const sdk::combat::fight::HitCounts pc = sdk::combat::fight::Counts(1);
    LOGI("[Stats] combat on=%d guestHits=%u engages=%u missed=%u engageMsLast=%u engageMsMax=%u fde=%u hits=%u "
         "attackers=%u playerFde=%u playerHits=%u | sight create/retarget/detect=%u/%u/%u puppetPicks=%u switches=%u "
         "detectKept=%u | alerts=%u receivers=%u direct=%u noPuppet=%u | fi rx=%u/%u/%u applied=%u/%u/%u failed=%u/%u/%u "
         "unresolved=%u dropped=%u stale=%u bhvTimeout=%u puppetFight=%d pfs=%u/%u | senseSkipped=%u lastBadOwner=%08X navNull=%u | loud rx=%u receivers=%u\n",
         Cfg().combat, g_guestHits, g_engages, g_missed,
         g_engLastMs, g_engMaxMs, hc.fde, hc.hits, hc.attackers, pc.fde, pc.hits, g_calls[0].load(), g_calls[1].load(),
         g_calls[2].load(), g_picks.load(), g_switches.load(), g_kept.load(), g_alerts, g_receivers, g_direct, g_noPuppet,
         g_fiRx[kEnter], g_fiRx[kAttack], g_fiRx[kExit], g_fiApplied[kEnter].load(), g_fiApplied[kAttack].load(),
         g_fiApplied[kExit].load(), g_fiFailed[kEnter].load(), g_fiFailed[kAttack].load(), g_fiFailed[kExit].load(),
         g_fiUnresolved, g_fiDropped, g_fiStale.load(), g_fiBhvTimeout.load(), g_pupFight.load(), g_pfsPosted.load(), g_pfsTries.load(),
         sdk::combat::sense::Skipped(), sdk::combat::sense::LastBadOwner(), sdk::combat::sense::NavNullHits(), g_loudRx, g_loudRecv);
    if (Cfg().sightOwnerRecheck)   // own line: the combat line above is judged and near the logger's 480 bytes
        LOGI("[Stats] sense recheck=%u\n", sdk::combat::sense::RecheckHits());
}

}  // namespace

void GuestHit(void* victim, bool victimAlive) {
    if (!Cfg().guards || !net::IsHost()) return;
    const uint64_t now = clock::NowUs();
    ++g_guestHits;
    ArmEngage(now);
    if (!Cfg().combat) return;   // negative control: count, do not alert
    void* pup = avatar::PuppetEntity(1);
    if (!pup) { ++g_noPuppet; return; }
    if (victimAlive && victim && sdk::combat::stim::PostStim(pup, victim, 257)) ++g_direct;
    if (now - g_lastAlertUs < 1000000) return;   // v1 PuppetAlertMs 1000
    g_lastAlertUs = now;
    const int ids[2] = { 8, 257 };                // v1 PuppetAlertIds "8,257" (conflict-gate s6 run 8)
    for (int id : ids) g_receivers += (uint32_t)sdk::combat::stim::Broadcast(pup, id, 32);
    ++g_alerts;
}

bool DevInjectIntent(unsigned char op, void* body) {
    if (net::IsHost() || !Cfg().combat || op < kEnter || op > kExit) return false;
    const uint32_t id = op == kExit ? 0 : guards::NetIdOfBody(body);
    if (op != kExit && !id) return false;
    SendIntent(op, id);
    return true;
}

void Init() {
    // v1 SenseOwnerGuard (default on there since 2026-11-16): with a puppet or synced guards in the world the sight check
    // met a null owner (v2 S-combat run 5 host crash at 0x0188F054). Pure-read gate, installed with either feature.
    if (Cfg().guards || Cfg().avatar >= 2) {
        if (sdk::combat::sense::InstallOwnerGuard()) LOGI("[Combat] sight-check owner guard installed (0x0101CAA0)\n");
        else LOGE("[Combat] sight-check owner guard NOT installed (0x0101CAA0 differs)\n");
        // v1 NavNullGuard (default on in v1's passing combat runs): run 15's host died at 0x01780657 inside a conflict.
        if (sdk::combat::sense::InstallNavNullGuard()) LOGI("[Combat] nav null guard installed (0x01780647)\n");
        else LOGE("[Combat] nav null guard NOT installed (0x01780647 differs)\n");
        if (Cfg().sightOwnerRecheck) {   // S-assassin M1 host crash 0x006F5F7E (engine/sense.cpp)
            if (sdk::combat::sense::InstallOwnerRecheck()) LOGI("[Combat] sight owner re-check installed (0x010390CB)\n");
            else LOGE("[Combat] sight owner re-check NOT installed (0x010390CB differs)\n");
        }
    }
    if (!Cfg().guards) return;   // no guards on the guest, no guest hits
    if (!sdk::combat::fight::InstallHitWatch()) LOGE("[Combat] hit count not installed (0x0064A080 differs)\n");
    tick::Register("combat", 260, &Tick);
    if (!Cfg().combat) { LOGI("[Combat] off ([Coop] Combat=0): hits on the guest's body counted only\n"); return; }
    if (!sdk::combat::stim::InstallSight(&Choose)) LOGE("[Combat] guard sight not installed (a call site differs) - guards see only the host\n");
    net::OnEventType(wire::kFightIntent, &OnFightIntent);
    net::OnEventType(wire::kGuestLoud, &OnGuestLoud);
    if (Cfg().avatar >= 2) tick::RegisterOwnUpdate("combat-puppet", &PuppetOwnUpdate);
    else LOGW("[Combat] [Coop] Avatar < 2: no puppet, so the guest's fights are not replayed here\n");
    LOGI("[Combat] on: guard sight, alert on guest hits, fight intents\n");
    if (Cfg().players > 2)   // the 3c stand-in predates ownership (Guards=2) and is slated for removal: not generalised
        LOGW("[Combat] Players=%d: the phase-3c stand-in (sight redirect, fight intents, shot relay) covers peer 1's body only "
             "(docs/v2/design/n-players.md)\n", Cfg().players);
}

}  // namespace v2::combat

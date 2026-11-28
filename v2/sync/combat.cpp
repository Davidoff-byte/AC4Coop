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
#include "combat.h"
#include "avatar.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/fight.h"
#include "../engine/stim.h"
#include "../engine/world.h"
#include "../net/net.h"

#include <windows.h>
#include <atomic>
#include <cmath>

namespace v2::combat {
namespace {

// ---- sight (engine threads) ----------------------------------------------------------------------------------------
struct Slot { uintptr_t obs; int puppet; uint64_t sinceMs, seenMs; };
constexpr int kSlots = 256;
Slot    g_tab[kSlots];
SRWLOCK g_lock = SRWLOCK_INIT;
std::atomic<uint32_t> g_calls[3], g_picks{0}, g_switches{0}, g_kept{0};

bool Pos(const void* e, float* p) { return engine::stim::EntityPos(e, p); }
uint32_t WorldOf(const void* e) { return engine::stim::EntityWorld(e); }
float D2(const float* a, const float* b) { const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2]; return dx * dx + dy * dy + dz * dz; }

void* __cdecl Choose(void* obs, void* player, int mode, void* los) {
    if (mode >= 0 && mode < 3) g_calls[mode].fetch_add(1, std::memory_order_relaxed);
    void* pup = avatar::PuppetEntity(1);   // two players: the guest's avatar is peer 1's puppet on the host
    if (!net::IsHost() || !obs || !player || !pup || pup == obs || WorldOf(pup) != WorldOf(player)) return player;
    const uint64_t nowMs = GetTickCount64();
    if (mode == 2 && los) {   // the detection reaction was created for the puppet: detect the puppet
        if (engine::stim::DetectTarget(los) == pup) {
            g_kept.fetch_add(1, std::memory_order_relaxed); g_picks.fetch_add(1, std::memory_order_relaxed);
            return pup;
        }
    }
    float po[3], pp[3], pq[3];
    if (!Pos(obs, po) || !Pos(player, pp) || !Pos(pup, pq)) return player;
    AcquireSRWLockExclusive(&g_lock);
    int slot = -1, freeSlot = -1;
    for (int i = 0; i < kSlots; ++i) {
        if (g_tab[i].obs == (uintptr_t)obs) { slot = i; break; }
        if (freeSlot < 0 && (g_tab[i].obs == 0 || nowMs - g_tab[i].seenMs > 60000)) freeSlot = i;
    }
    int pick = slot >= 0 ? g_tab[slot].puppet : 0;
    if (mode != 2) {
        const float dp = D2(po, pp), dq = D2(po, pq);
        if (slot < 0) {
            pick = dq < dp ? 1 : 0;
            slot = freeSlot;
            if (slot >= 0) { g_tab[slot] = Slot{ (uintptr_t)obs, pick, nowMs, nowMs }; }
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

void Tick(void*, uint64_t) {
    const uint64_t now = clock::NowUs();
    engine::fight::Watch(0, net::IsHost() ? avatar::PuppetEntity(1) : nullptr);
    engine::fight::Watch(1, engine::LocalPlayerEntity());   // the context control: is anyone here fighting at all?
    const engine::fight::HitCounts hc = engine::fight::Counts(0);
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
    if (now - g_lastStatsUs < 5000000) return;
    g_lastStatsUs = now;
    if (!net::IsHost()) return;
    const engine::fight::HitCounts pc = engine::fight::Counts(1);
    LOGI("[Stats] combat on=%d guestHits=%u engages=%u missed=%u engageMsLast=%u engageMsMax=%u fde=%u hits=%u "
         "attackers=%u playerFde=%u playerHits=%u | sight create/retarget/detect=%u/%u/%u puppetPicks=%u switches=%u "
         "detectKept=%u | alerts=%u receivers=%u direct=%u noPuppet=%u\n", Cfg().combat, g_guestHits, g_engages, g_missed,
         g_engLastMs, g_engMaxMs, hc.fde, hc.hits, hc.attackers, pc.fde, pc.hits, g_calls[0].load(), g_calls[1].load(),
         g_calls[2].load(), g_picks.load(), g_switches.load(), g_kept.load(), g_alerts, g_receivers, g_direct, g_noPuppet);
}

}  // namespace

void GuestHit(void* victim, bool victimAlive) {
    if (!Cfg().guards || !net::IsHost()) return;
    const uint64_t now = clock::NowUs();
    ++g_guestHits;
    if (!g_pending && now - g_lastFdeUs > 10000000) { g_pending = true; g_engT0 = now; engine::fight::ArmFirst(0); }
    if (!Cfg().combat) return;   // negative control: count, do not alert
    void* pup = avatar::PuppetEntity(1);
    if (!pup) { ++g_noPuppet; return; }
    if (victimAlive && victim && engine::stim::PostStim(pup, victim, 257)) ++g_direct;
    if (now - g_lastAlertUs < 1000000) return;   // v1 PuppetAlertMs 1000
    g_lastAlertUs = now;
    const int ids[2] = { 8, 257 };                // v1 PuppetAlertIds "8,257" (conflict-gate s6 run 8)
    for (int id : ids) g_receivers += (uint32_t)engine::stim::Broadcast(pup, id, 32);
    ++g_alerts;
}

void Init() {
    if (!Cfg().guards) return;   // no guards on the guest, no guest hits
    if (!engine::fight::InstallHitWatch()) LOGE("[Combat] hit count not installed (0x0064A080 differs)\n");
    tick::Register("combat", 260, &Tick);
    if (!Cfg().combat) { LOGI("[Combat] off ([Coop] Combat=0): hits on the guest's body counted only\n"); return; }
    if (!engine::stim::InstallSight(&Choose)) LOGE("[Combat] guard sight not installed (a call site differs) - guards see only the host\n");
    LOGI("[Combat] on: guard sight + alert on guest hits\n");
}

}  // namespace v2::combat

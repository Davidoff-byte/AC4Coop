#include "tick.h"
#include "clock.h"
#include "hooks.h"
#include "log.h"
#include "config.h"
#include "../engine/world.h"
#include "../engine/coopclass.h"

#include <windows.h>
#include <atomic>
#include <cstring>

namespace v2::tick {
namespace {

// Human update site (v1 phase1.cpp RVA_HumanUpdate 0x12FAACD, 6 stolen bytes = mov ecx,[esi+108h]; esi = Human).
constexpr uintptr_t kHumanUpdateVa = 0x016FAACD;
const uint8_t       kHumanUpdateBytes[6] = { 0x8B, 0x8E, 0x08, 0x01, 0x00, 0x00 };
uintptr_t           g_resume = 0;

struct Module { const char* name; int order; TickFn fn; };
struct Own    { const char* name; OwnUpdateFn fn; };
Module g_mods[32]; int g_modN = 0;
Own    g_own[16];  int g_ownN = 0;

// Command queue: bounded MPSC (Vyukov cells), drained at the start of the tick.
struct Cmd { std::atomic<uint32_t> seq; CmdFn fn; uint32_t size; uint8_t args[56]; };
constexpr uint32_t kCmds = 256;
Cmd                   g_cmd[kCmds];
std::atomic<uint32_t> g_cmdEnq{0};
uint32_t              g_cmdDeq = 0;   // tick thread only
std::atomic<uint32_t> g_cmdDropped{0};

std::atomic<void*>    g_player{nullptr};      // the player's Human (cached; validated in the tick)
std::atomic<int>      g_inTick{0};
// Audit 2026-12-08: the HumanUpdate hook goes in before modules::Init fills g_mods / g_own (Register shifts entries while
// bumping the count), so a Human updating at the title could read a half-moved table. Nothing runs until Ready().
std::atomic<int>      g_ready{0};
std::atomic<uint64_t> g_lastTickUs{0};
std::atomic<uint64_t> g_ticks{0};
std::atomic<int>      g_inWorld{0};
std::atomic<uint32_t> g_worldGen{1};          // bumped when the world is left (tick.h WorldGen)
std::atomic<uint64_t> g_lastResolveUs{0};
std::atomic<int>      g_fallback{0};
void*                 g_lastValidated = nullptr;   // RunTick only (under g_inTick)
uint64_t              g_lastValidatedUs = 0;       // RunTick only: when g_lastValidated was read
void*                 g_worldAtIn = nullptr;       // RunTick only: the World when we entered it ([Coop] SwapKeepsWorld)
std::atomic<uint32_t> g_swaps{0};

// Fallback frame clock. At the helm the player's update stops reaching the hook (v1 b52ce83, ctx 25). Wall time alone
// cannot tell that from a hitch: after a 150 ms stall the first update of any Human looks like "player silent 150 ms"
// (2026-11-28 boot logs: 1-5 false fallbacks per 5 s). So frames are counted with a witness, one non-player Human
// (one update per frame): the player missed kFallbackFrames of its updates = the player is being skipped. A hitch
// stalls the witness too, so it adds at most one or two.
constexpr int         kFallbackFrames = 6;   // ~100 ms at 60 fps (v1's 100 ms)
std::atomic<void*>    g_witness{nullptr};    // compared only, never dereferenced
std::atomic<int>      g_witnessFrames{0};    // witness updates since the player's last update
std::atomic<uint64_t> g_witnessUs{0};

// stats (tick thread)
uint64_t g_statT0 = 0, g_statTicks = 0, g_statFallback = 0, g_statMaxUs = 0, g_statEpisodes = 0;

void DrainCommands() {
    for (;;) {
        Cmd& c = g_cmd[g_cmdDeq & (kCmds - 1)];
        if (c.seq.load(std::memory_order_acquire) != g_cmdDeq + 1) return;
        const CmdFn fn = c.fn;
        uint8_t args[56]; memcpy(args, c.args, c.size);
        c.seq.store(g_cmdDeq + kCmds, std::memory_order_release);
        ++g_cmdDeq;
        fn(args);                     // engine work, no SEH (R2)
    }
}

void RunTick(void* human, bool fallback) {
    int expected = 0;
    if (!g_inTick.compare_exchange_strong(expected, 1)) return;   // one tick at a time
    const uint64_t t0 = clock::NowUs();
    // Validate the cached player every 500 ms (respawn / reload replaces the Human). "In world" = the same player Human
    // at two validations in a row (>= 0.5 s): at the title a player Human exists for a moment, and one module tick ran
    // there (S-link 2026-11-28 18:01, both copies at ~4.5 s, before "[Tick] in world" at 97 / 110 s).
    // Also at the onset of a fallback episode: outside the helm one starts when the player's Human stops updating, which
    // is how a reload begins (run 7 of S-combat, 2026-11-29: "fallback on" 0.5 s after the player was replaced).
    const bool fallbackOnset = fallback && !g_fallback.load();
    if (fallbackOnset || t0 - g_lastResolveUs.load() > 500000) {
        g_lastResolveUs.store(t0);
        void* ph = engine::LocalPlayerHuman();
        g_player.store(ph);
        int now = (ph && ph == human && ph == g_lastValidated) ? 1 : 0;
        // The onset check may only take the world away: entering it still needs two validations >= 0.5 s apart (S-reload
        // 2026-11-29 on 35dd800: "left" at 202.140 and "in" again at 202.172, from the onset check right after).
        if (fallbackOnset && t0 - g_lastValidatedUs < 500000 && !g_inWorld.load()) now = 0;
        g_lastValidatedUs = t0;
        if (ph != g_lastValidated) LOGI("[Tick] validate: player %p (was %p), updating human %p\n", ph, g_lastValidated, human);
        // [Coop] SwapKeepsWorld (krys 2026-12-12: changing sword / outfit in the captain's cabin left the camera off the
        // player and the world white, both copies, two runs): the game replaces the player's Human in the SAME World for an
        // equipment change (logs s11/s12: player human changed, World pointer and naval manager unchanged). Counting that as
        // a world reload made every module forget its bodies and rebuild the partner's puppet ~2 s later, while the swap was
        // still in progress. With the flag on, a new player Human in the same World is a player swap, not a reload: the
        // world generation stays, and the tick follows the new Human.
        if (Cfg().swapKeepsWorld && ph && g_lastValidated && ph != g_lastValidated && g_inWorld.load() && g_worldAtIn &&
            engine::CurrentWorld() == g_worldAtIn) {
            g_swaps.fetch_add(1);
            LOGI("[Tick] player replaced in the same world (%p -> %p, world %p, gen %u kept; swap %u)\n", g_lastValidated, ph, g_worldAtIn,
                 g_worldGen.load(), g_swaps.load());
            g_lastValidated = ph;
            if (ph != human) { g_inTick.store(0); return; }   // the new Human's own update runs the tick
            now = 1;
        }
        g_lastValidated = ph;
        if (now != g_inWorld.load()) {
            if (!now) g_inWorld.store(0);   // own updates stop first
            const uint32_t gen = now ? g_worldGen.load() : g_worldGen.fetch_add(1) + 1;
            LOGI("[Tick] %s world (player human %p, world gen %u)\n", now ? "in" : "left", ph, gen);
            g_worldAtIn = now ? engine::CurrentWorld() : nullptr;
        }
        g_inWorld.store(now);
        if (!ph || ph != human) { g_inTick.store(0); return; }
    }
    if (!g_inWorld.load()) { g_inTick.store(0); return; }   // modules run in the world only
    if (fallback != (g_fallback.load() != 0)) {
        g_fallback.store(fallback ? 1 : 0);
        if (fallback) ++g_statEpisodes;
        LOGW("[Tick] fallback %s (player update %s the hook; witness frames %d)\n", fallback ? "on" : "off",
             fallback ? "stopped reaching" : "reaches", g_witnessFrames.load());
    }
    DrainCommands();
    for (int i = 0; i < g_modN; ++i) g_mods[i].fn(human, t0);   // fixed order, no SEH (R2)
    const uint64_t t1 = clock::NowUs();
    g_lastTickUs.store(t1);
    g_ticks.fetch_add(1);
    // 5 s stats
    ++g_statTicks; if (fallback) ++g_statFallback;
    if (t1 - t0 > g_statMaxUs) g_statMaxUs = t1 - t0;
    if (!g_statT0) g_statT0 = t1;
    if (t1 - g_statT0 >= 5000000) {
        const double s = (double)(t1 - g_statT0) / 1e6;
        LOGI("[Stats] tick hz=%.1f fallback=%llu episodes=%llu maxUs=%llu cmdDropped=%u logDropped=%u\n", g_statTicks / s,
             (unsigned long long)g_statFallback, (unsigned long long)g_statEpisodes, (unsigned long long)g_statMaxUs,
             g_cmdDropped.load(), log::Dropped());
        if (engine::coopclass::Enabled()) {   // [Coop] CoopClasses (docs/v2/re/coop-classes.md live check C2)
            const engine::coopclass::Stats c = engine::coopclass::Counters();
            LOGI("[Stats] coopclass adopts=%u already=%u refused=%u releases=%u updates human=%u animal=%u\n", c.adopts,
                 c.already, c.refused, c.releases, c.updates[engine::coopclass::kHuman], c.updates[engine::coopclass::kAnimal]);
        }
        g_statT0 = t1; g_statTicks = g_statFallback = g_statMaxUs = g_statEpisodes = 0;
    }
    g_inTick.store(0);
}

void __cdecl OnHumanUpdate(void* human) {
    if (!g_ready.load(std::memory_order_acquire)) return;
    void* player = g_player.load(std::memory_order_relaxed);
    if (human && human == player) { g_witnessFrames.store(0); RunTick(human, false); return; }
    const uint64_t now = clock::NowUs();
    if (!player) {
        // Find the player: read-only engine getters, at most every 250 ms across all threads.
        const uint64_t last = g_lastResolveUs.load();
        if (now - last < 250000) return;
        uint64_t exp = last;
        if (!g_lastResolveUs.compare_exchange_strong(exp, now)) return;
        void* ph = engine::LocalPlayerHuman();          // its own next update runs the tick (and validates it)
        g_player.store(ph);
        static void* s_logged = nullptr;
        if (ph && ph != s_logged) { s_logged = ph; LOGI("[Tick] player human resolved: %p (in world after two validations)\n", ph); }
        return;
    }
    // Fallback (see g_witness): once the player missed kFallbackFrames witness frames, every witness update runs a tick,
    // until the player's own update comes back and resets the count.
    void* w = g_witness.load(std::memory_order_relaxed);
    if (w == human) {
        g_witnessUs.store(now, std::memory_order_relaxed);
        if (g_witnessFrames.fetch_add(1) + 1 >= kFallbackFrames) RunTick(player, true);
    } else if (!w || now - g_witnessUs.load(std::memory_order_relaxed) > 250000) {   // none yet, or it stopped updating
        if (g_witness.compare_exchange_strong(w, human)) { g_witnessUs.store(now); g_witnessFrames.store(0); }
    }
    if (!g_inWorld.load(std::memory_order_acquire)) return;   // a load or reload: the handlers' bodies may be freed
    // A co-op body (engine/coopclass, [Coop] CoopClasses): its own class update runs the handlers after the engine's
    // update (OnCoopUpdate), so each body's handlers still run once per update.
    if (engine::coopclass::KindOf(human) >= 0) return;
    for (int i = 0; i < g_ownN; ++i) g_own[i].fn(human);
}

__declspec(naked) void HumanUpdateDetour() {
    __asm {
        pushad
        pushfd
        push esi
        call OnHumanUpdate
        add  esp, 4
        popfd
        popad
        mov  ecx, [esi + 0x108]     // the stolen instruction
        jmp  dword ptr [g_resume]
    }
}

}  // namespace

bool Install() {
    for (uint32_t i = 0; i < kCmds; ++i) g_cmd[i].seq.store(i, std::memory_order_relaxed);
    // Another mod already jumps out of this site (Kamzik123's AC4BFCommunityPatches Cheats module patches the same
    // 6 bytes, cp::Patch::Jump at 0x16FAACD): name the module, since the expected-bytes check below then refuses ours.
    const uint8_t* site = (const uint8_t*)kHumanUpdateVa;
    if (site[0] == 0xE9) {
        const uintptr_t dest = kHumanUpdateVa + 5 + *(const int32_t*)(site + 1);
        HMODULE m = nullptr; char path[MAX_PATH] = "?";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)dest, &m) && m)
            GetModuleFileNameA(m, path, sizeof path);
        LOGE("[tick] Human update 0x016FAACD is already patched by another mod (jmp %08X in %s) - the co-op tick cannot install. "
             "If that is AC4BFCommunityPatches, set Cheats.dll=False under [Modules] in CommunityPatches\\CommunityPatches.ini\n", (unsigned)dest, path);
    }
    return hooks::JmpDetour("tick", "HumanUpdate", kHumanUpdateVa, kHumanUpdateBytes, sizeof(kHumanUpdateBytes),
                            (void*)&HumanUpdateDetour, &g_resume);
}

void Ready() { g_ready.store(1, std::memory_order_release); }

namespace {
constexpr uintptr_t kAnimalUpdateSlot = 0x0272CB28;   // AnimalActor vt 0x0272CAF0 + 14 * 4
constexpr uintptr_t kAnimalUpdateFn   = 0x01C9B7D0;
void* g_animalOrig = nullptr;
std::atomic<uint32_t> g_animalCalls{0};
OwnUpdateFn g_animalPre = nullptr;   // AnimalRelay: runs first in every AnimalActor update (owned.cpp binds actors to entries)
void __cdecl OnAnimalUpdate(void* actor) {
    g_animalCalls.fetch_add(1, std::memory_order_relaxed);   // every AnimalActor update anywhere in the world (diagnostic)
    if (!actor || !g_ready.load(std::memory_order_acquire) || !g_inWorld.load(std::memory_order_acquire)) return;
    if (g_animalPre) g_animalPre(actor);
    for (int i = 0; i < g_ownN; ++i) g_own[i].fn(actor);
}
__declspec(naked) void AnimalUpdateThunk() {   // thiscall: ecx = the AnimalActor; every register and the stack kept
    __asm {
        pushad
        pushfd
        push ecx
        call OnAnimalUpdate
        add  esp, 4
        popfd
        popad
        jmp  dword ptr [g_animalOrig]
    }
}
}  // namespace

namespace {
// The co-op classes' update (engine/coopclass): a body the sync layer adopted gets its handlers here, from its own class
// update, after the engine's update of it; the shared paths above skip it. An AnimalActor that is a co-op body no longer
// passes through the shared slot thunk, so AnimalPre runs here too.
void OnCoopUpdate(void* actor, int kind) {
    if (!actor || !g_ready.load(std::memory_order_acquire) || !g_inWorld.load(std::memory_order_acquire)) return;
    if (kind == engine::coopclass::kAnimal && g_animalPre) g_animalPre(actor);
    for (int i = 0; i < g_ownN; ++i) g_own[i].fn(actor);
}
}  // namespace

void InstallCoopClasses() { engine::coopclass::SetUpdate(&OnCoopUpdate); }

void SetAnimalPre(OwnUpdateFn fn) { g_animalPre = fn; }
uint32_t AnimalUpdates() { return g_animalCalls.load(std::memory_order_relaxed); }

bool InstallAnimalUpdate() {
    return hooks::PointerSlot("tick", "AnimalActorUpdate", (void**)kAnimalUpdateSlot, (void*)&AnimalUpdateThunk, &g_animalOrig, kAnimalUpdateFn);
}

void Register(const char* name, int order, TickFn fn) {
    if (g_modN >= 32) { LOGE("[Tick] module %s dropped: the table holds 32\n", name); return; }
    int i = g_modN++;
    while (i > 0 && g_mods[i - 1].order > order) { g_mods[i] = g_mods[i - 1]; --i; }
    g_mods[i] = { name, order, fn };
    LOGI("[Tick] module %s order %d\n", name, order);
}

void RegisterOwnUpdate(const char* name, OwnUpdateFn fn) {
    if (g_ownN >= 16) return;
    g_own[g_ownN++] = { name, fn };
    LOGI("[Tick] own-update %s\n", name);
}

bool Post(CmdFn fn, const void* args, uint32_t size) {
    if (!fn || size > sizeof(Cmd::args)) return false;
    uint32_t pos = g_cmdEnq.load(std::memory_order_relaxed);
    Cmd* c = nullptr;
    for (;;) {
        c = &g_cmd[pos & (kCmds - 1)];
        const int32_t dif = (int32_t)(c->seq.load(std::memory_order_acquire) - pos);
        if (dif == 0) { if (g_cmdEnq.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) break; }
        else if (dif < 0) { g_cmdDropped.fetch_add(1); return false; }
        else pos = g_cmdEnq.load(std::memory_order_relaxed);
    }
    c->fn = fn; c->size = size;
    if (size) memcpy(c->args, args, size);
    c->seq.store(pos + 1, std::memory_order_release);
    return true;
}

bool     InWorld() { return g_inWorld.load() != 0; }
uint32_t WorldGen() { return g_worldGen.load(std::memory_order_acquire); }
uint32_t PlayerSwaps() { return g_swaps.load(); }
void*    PlayerHuman() { return g_player.load(); }
uint64_t TickCount() { return g_ticks.load(); }

}  // namespace v2::tick

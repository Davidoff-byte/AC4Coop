#include "modules.h"
#include "core/config.h"
#include "core/log.h"
#include "core/tick.h"
#include "net/net.h"
#include "sync/presence.h"
#include "sync/avatar.h"
#include "sync/guards.h"
#include "sync/owned.h"
#include "sync/combat.h"
#include "sync/ships.h"
#include "sync/peership.h"
#include "sync/weather.h"
#include "sync/worldtime.h"
#include "sync/aifire.h"
#include "sync/drops.h"
#include "sync/forts.h"
#include "sync/marker.h"
#include "sync/regroup.h"
#include "sync/shipfire.h"
#include "sync/ghostfaction.h"
#include "sync/hitfx.h"
#include "sync/travel.h"
#include "sync/rewards.h"
#include "sync/shiplook.h"
#include "sync/puppetlook.h"
#include "sync/notoriety.h"
#include "sync/pausebeat.h"
#include "sync/status.h"
#include "sync/mission.h"
#include "sync/savefollow.h"
#include "sync/walkship.h"
#include "sync/smoke.h"
#include "sync/darts.h"
#include "sync/collect.h"
#include "engine/actguard.h"
#include "engine/scguard.h"
#include "engine/ship.h"
#include "sdk/spawn.h"
#include "sdk/plugin.h"
#include "../hotswap/hs_coop.h"
#ifdef AC4COOP_DEVTOOLS
#include "dev/pilot.h"
#include "dev/peership_test.h"
#include "dev/puppet_stress.h"
#include "sdk/examples/examples.h"
#include <windows.h>
#include <process.h>
#endif

namespace v2::modules {
namespace {
#ifdef AC4COOP_DEVTOOLS
// DevTools: the pilot bridge (tools/pilot.py). Its 20 Hz poll retries the import patch / window subclass / Present patch.
void PilotTick(void* human, uint64_t) { Pilot::OnPlayerFrame(human); }
unsigned __stdcall PilotPoll(void*) { for (;;) { Pilot::Poll(); Sleep(50); } }
#endif
}  // namespace

void Init() {
    // Tick order bands: 100 net in, 200 sync apply, 300 capture, 900 dev.
    if (Cfg().shipSails == 1) {
        if (engine::ship::InstallSailHook()) LOGI("[Ship] ship sails on: the nav apply 0x01A64880 takes the host's sail state on bound hulls and ghosts\n");
        else LOGE("[Ship] ship sails: the nav apply hook at 0x01A64880 was refused; sails stay local\n");
    }
    if (Cfg().statechartGuard) {
        if (engine::scguard::Install()) LOGI("[SC] statechart guard on (0x00A01BA0)\n");
        else LOGE("[SC] statechart guard: the transition hook at 0x00A01BA0 was refused\n");
    }
    if (Cfg().removeOnce) {   // crash 0x009F9444 (R6 attempt 3): a hull the engine removed was removed by us again (engine/ship)
        if (engine::ship::EnableRemoveWatch())
            LOGI("[Ship] remove-once watch on (0x005A8AC0): a ship we built that the engine removes is forgotten, never removed again\n");
        else LOGE("[Ship] remove-once watch refused (0x005A8AC0 prologue): ships the engine removes may be removed twice\n");
    }
    if (Cfg().actionNullGuard) {   // crash 0x00681AED (engine/actguard); not tied to the link: the puppet outlives a drop
        if (engine::actguard::Install(Cfg().actionNullGuard)) {
            LOGI("[Guard] action null guard on, mode %d (0x00681AC9: %s takes AnimNode_Dispatch's default case)\n", Cfg().actionNullGuard,
                 Cfg().actionNullGuard == 2 ? "a node the switch would dereference null in" : "a node with a null +0x114 / +0x118");
            tick::Register("actguard", 950, [](void*, uint64_t nowUs) {
                static uint64_t s_last = 0; static uint32_t s_shown = 0;
                const engine::actguard::Counts c = engine::actguard::Get();
                if (c.skipped + c.wouldCrash != s_shown && nowUs - s_last >= 5000000) {
                    s_last = nowUs; s_shown = c.skipped + c.wouldCrash;
                    LOGI("[Stats] actguard hits=%u wouldCrash=%u by state 1/2/3/4/6=%u/%u/%u/%u/%u\n", c.skipped, c.wouldCrash, c.byState[1],
                         c.byState[2], c.byState[3], c.byState[4], c.byState[6]);
                }
            });
        } else LOGE("[Guard] action null guard refused (0x00681AC9 differs)\n");
    }
    sdk::spawn::InstallFeedStats();   // [Stats] spawnfeed: every finished spawn of any kind (sdk/spawnfeed.h)
    hs_coop::Init();   // [Hotswap] F11 item panel (Enabled=1 default): tick order 990, own Present hook
    if (net::Start()) {
        tick::Register("net-in", 100, [](void*, uint64_t) { net::TickDrain(); });   // every received record and event
        presence::Init();   // phase 1: the presence / beat oracle
        puppetlook::Init(); // [Coop] PuppetLook: the partner's body wears its own outfit
        avatar::Init();     // phase 2: the avatar stream
        guards::Init();     // phase 3a-b: the host's guards on the guest, kills both ways ([Coop] Guards=1)
        owned::Init();      // phase 3B: guards owned per spawn key, moved by distance ([Coop] Guards=2)
        combat::Init();     // phase 3c: guard sight of the guest's body, alert on guest hits
        ships::Init();      // phase 4a: the host's AI ships on the guest ([Coop] AiShips=1)
        peership::Init();   // phase 4b: the partner's Jackdaw ([Coop] PeerShip=1)
        weather::Init();    // the guest's weather follows the host's ([Coop] WorldWeather=1)
        worldtime::Init();  // the guest's time of day follows the host's ([Coop] WorldTime=1)
        forts::Init();      // fort tower hits cross copies ([Coop] Forts=1)
        drops::Init();      // a sinking ship's drops once on every copy ([Coop] SinkDrops)
        aifire::Init();     // probe: which volley implementation ships fire through ([Log] AiFire)
        marker::Init();     // the partner on the minimap ([Coop] PartnerMarker=1)
        regroup::Init();    // go to the partner's side ([Coop] RegroupKey)
        shipfire::Init();   // the partner's broadsides on its ghost ([Coop] PeerShipFire)
        ghostfaction::Init();   // the partner's ghost takes our ship's faction ([Coop] GhostFaction)
        hitfx::Init();      // melee hit FX and sounds on the other copies ([Coop] HitFx, [Log] HitFx; phase 3E)
        travel::Init();     // travel together ([Coop] TravelFollow, TravelKey)
        rewards::Init();    // the engine's own naval rewards for both players who hit a ship ([Coop] SharedRewards)
        shiplook::Init();   // the partner's ghost wears the partner's customization ([Coop] PeerShipLook)
        notoriety::Init();      // one wanted level per kind for the pair ([Coop] SharedNotoriety)
        pausebeat::Init();      // a paused copy tells its peers from the net thread ([Coop] PauseBeat)
        status::Init();         // our player's life / dead / loading to every peer ([Coop] PlayerStatus)
        mission::Init();        // our story mission + objective to every peer, compared ([Coop] MissionObserve)
        savefollow::Init();     // the guest loads and writes the host's game save ([Coop] SaveFollow)
        walkship::Init();   // standing on the partner's ghost ([Coop] WalkPartnerShip)
        smoke::Init();      // smoke bombs on the other copies ([Coop] SmokeSync)
        darts::Init();      // blowpipe dart effects, observed and compared ([Coop] DartObserve)
    }
    collect::Init();        // chests / collectibles ([Log] CollectProbe; [Coop] SharedCollect); the probe runs without a link
#ifdef AC4COOP_DEVTOOLS
    if (Cfg().pilot) {
        Pilot::Init();
        tick::Register("pilot", 900, &PilotTick);
        _beginthreadex(nullptr, 0, PilotPoll, nullptr, 0, nullptr);
    }
    dev::InitPuppetStress();
    dev::InitPeerShipTest();
    sdk::examples::Init();   // [Dev] SdkExamples / SdkCensusSec (v2/sdk/examples)
#endif
    sdk::plugin::InitAll();  // drop-in plugins (sdk/plugin.h, AC4COOP_PLUGIN), every build: after every module, before tick::Ready
}

}  // namespace v2::modules

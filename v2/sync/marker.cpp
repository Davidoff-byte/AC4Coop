// sync/marker (marker.h).
#include "marker.h"
#include "avatar.h"
#include "peership.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../sdk/player.h"
#include "../net/net.h"

namespace v2::marker {
namespace {

constexpr uint32_t kType = 0x29;   // the escort / follow NPC marker (GcLEscort / GcLFollow default)
struct Slot { sdk::player::mapicon::Key key; void* ent; uint32_t gen; bool onShip; };
Slot g_s[net::kMaxPeers];
uint64_t g_lastUs = 0;
uint32_t s_adds = 0, s_removes = 0, s_fails = 0;
bool g_loggedLegacy = false;

void Tick(void*, uint64_t nowUs) {
    if (nowUs - g_lastUs < 1000000) return;   // once a second
    g_lastUs = nowUs;
    if (!g_loggedLegacy) {
        const int legacy = sdk::player::mapicon::LegacyMode();
        if (legacy >= 0) { g_loggedLegacy = true; LOGI("[Marker] map icon manager: UseLegacyMapMarkers=%d\n", legacy); }
    }
    for (uint8_t peer = 0; peer < net::kMaxPeers; ++peer) {
        Slot& s = g_s[peer];
        void* want = nullptr; bool onShip = false;
        if (peer != net::SelfId() && net::PeerLive(peer)) {
            want = avatar::PuppetEntity(peer);
            if (!want) { want = peership::GhostEntity(peer); onShip = want != nullptr; }
        }
        if (want == s.ent && (!want || s.gen == tick::WorldGen())) continue;
        if (s.key.cell) {
            // a world reload freed the old entity: its key still holds our reference to the handle cell, released here
            sdk::player::mapicon::Remove(&s.key); ++s_removes;
            LOGI("[Marker] peer %u marker removed (entity %p)\n", peer, s.ent);
        }
        s.ent = nullptr; s.onShip = false;
        if (!want) continue;
        if (sdk::player::mapicon::Add(&s.key, want, onShip ? 0x7E : 0x7F, kType)) {
            s.ent = want; s.gen = tick::WorldGen(); s.onShip = onShip; ++s_adds;
            LOGI("[Marker] peer %u marker on its %s %p (type 0x%X)\n", peer, onShip ? "ship" : "body", want, kType);
        } else {
            ++s_fails;
            static uint32_t s_failLines = 0;
            if (s_failLines++ < 20) LOGW("[Marker] peer %u: no marker on %p (no manager, handle or settings)\n", peer, want);
        }
    }
}

}  // namespace

void Init() {
    if (!Cfg().partnerMarker) return;
    tick::Register("marker", 265, &Tick);
    LOGI("[Marker] on: the partner's body (else its ship) gets the engine's follow map icon (type 0x%X)\n", kType);
}

}  // namespace v2::marker

#include "hitfx.h"
#include "avatar.h"
#include "kinds.h"
#include "owned.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../sdk/player.h"
#include "../sdk/combat.h"
#include "../sdk/entity.h"
#include "../sdk/world.h"
#include "../net/net.h"

#include <cstdio>
#include <cstring>

namespace v2::hitfx {
namespace {

constexpr uint32_t kPlayerRef = 0xFF000000u;   // | peer id; a guard ref is its NetId (allocator byte < 0xFF)
constexpr uint64_t kCountUs = 5000000;
constexpr uint32_t kLineCap = 1500;
uint32_t s_lines = 0, s_native = 0, s_nativeSynced = 0, s_tx = 0, s_rx = 0, s_replayed = 0, s_noBody = 0, s_fx = 0, s_sound = 0, s_soundSet = 0;
uint64_t g_lastCountUs = 0;
uint32_t g_recent[4] = {};   // NetIds of the guards in the newest hits (watch slots 4-7)
int      g_recentN = 0;

void* PeerBody(uint8_t p, void* me) { return p == net::SelfId() ? me : avatar::PuppetEntity(p); }

uint32_t RefOf(void* ent, void* me, bool* native) {
    *native = false;
    if (!ent) return 0;
    if (ent == me) { *native = true; return kPlayerRef | net::SelfId(); }
    for (uint8_t p = 0; p < net::kMaxPeers; ++p)
        if (p != net::SelfId() && net::PeerLive(p) && avatar::PuppetEntity(p) == ent) return kPlayerRef | p;
    bool own = false;
    const uint32_t id = owned::NetIdOf(ent, &own);
    *native = id && own;
    return id;
}

void* BodyOfRef(uint32_t ref, void* me) {
    if ((ref & 0xFF000000u) == kPlayerRef) return PeerBody((uint8_t)(ref & 0xFF), me);
    return owned::BodyOf(ref);
}

const char* RefName(uint32_t ref, char* buf) {
    if (!ref) return "-";
    if ((ref & 0xFF000000u) == kPlayerRef) sprintf_s(buf, 16, "player%u", ref & 0xFF);
    else sprintf_s(buf, 16, "%08X", ref);
    return buf;
}

void Remember(uint32_t ref) {
    if (!ref || (ref & 0xFF000000u) == kPlayerRef) return;
    for (int i = 0; i < g_recentN; ++i) if (g_recent[i] == ref) return;
    if (g_recentN < 4) g_recent[g_recentN++] = ref;
    else { memmove(g_recent, g_recent + 1, sizeof(uint32_t) * 3); g_recent[3] = ref; }
}

void OnHitFx(const net::InEvent& in) {
    if (!Cfg().hitFx) return;
    net::Reader rd(in.ev.data, in.ev.len);
    const uint32_t aRef = rd.U32(), tRef = rd.U32(), wt = rd.U32();
    const uint8_t a3 = rd.U8(), a4 = rd.U8(), a5 = rd.U8();
    if (!rd.ok()) return;
    ++s_rx;
    void* me = sdk::world::LocalPlayerEntity();
    void* att = BodyOfRef(aRef, me);
    void* tgt = BodyOfRef(tRef, me);
    Remember(aRef); Remember(tRef);
    char b1[16], b2[16];
    if (!att || !tgt) {
        ++s_noBody;
        if (s_lines < kLineCap) { ++s_lines; LOGI("[FX] replay from peer %u: attacker %s target %s: no body here (%s) host %llu us\n", in.peer,
                                                  RefName(aRef, b1), RefName(tRef, b2), !att ? "attacker" : "target", (unsigned long long)net::HostNowUs()); }
        return;
    }
    void* weapon = sdk::combat::hitfx::WeaponOf(sdk::entity::HumanOf(att));
    // 2026-12-07 (polish: no hit sound, S 0/3): the replica attacker holds no weapon here, and the engine's sound set for a
    // weapon type other than 0 / 11 comes from a weapon entity's component (sub_F9DDA0 -> sub_F968F0, IDA): one of our own
    // worn weapons of the same type stands in as the set's source (the sound still plays on the target)
    // Run 1 of that check: no worn weapon of ours had type 1 (FightScope's type numbering is not the WeaponComponent's), so
    // first the attacker body's own worn weapon (its sword on its bone), then ours of the same type.
    int subst = 0, wornType = -1;
    if (!weapon && wt != 0 && wt != 11) {
        weapon = sdk::player::gear::WornWeaponOf(att, &wornType); subst = weapon ? 2 : 0;
        if (!weapon) { weapon = sdk::player::gear::LocalWeaponOfType((int)wt); subst = weapon ? 1 : -1; }
    }
    const int done = sdk::combat::hitfx::Replay(att, tgt, weapon, wt, a3, a4, a5);
    ++s_replayed; if (done & 1) ++s_fx; if (done & 2) ++s_sound; if (done & 4) ++s_soundSet;
    if (s_lines < kLineCap) {   // the first line's shape is tools/hitfx_judge.py's REPLAY (unchanged since 2026-12-01)
        ++s_lines;
        LOGI("[FX] replay from peer %u: attacker %s target %s wt %u a3 %u a5 %u weapon %p: fx %d sound %d set %d host %llu us\n",
             in.peer, RefName(aRef, b1), RefName(tRef, b2), wt, a3, a5, weapon, done & 1, (done >> 1) & 1, (done >> 2) & 1,
             (unsigned long long)net::HostNowUs());
        LOGI("[FX] replay detail: a4 %u attacker fx %d player-target fx %d real handle %d sound source %s (worn type %d)\n", a4,
             (done >> 3) & 1, (done >> 5) & 1, (done >> 4) & 1,
             subst == 2 ? "the attacker's worn weapon" : subst == 1 ? "our worn weapon" : subst < 0 ? "none" : "its own", wornType);
    }
}

void Tick(void*, uint64_t nowUs) {
    void* me = sdk::world::LocalPlayerEntity();
    // watch slots: 0 our player, 1-3 the puppets, 4-7 the guards in the newest hits
    sdk::combat::hitfx::Watch(0, me);
    int slot = 1;
    for (uint8_t p = 0; p < net::kMaxPeers && slot < 4; ++p) if (p != net::SelfId() && net::PeerLive(p)) sdk::combat::hitfx::Watch(slot++, avatar::PuppetEntity(p));
    while (slot < 4) sdk::combat::hitfx::Watch(slot++, nullptr);
    for (int i = 0; i < 4; ++i) sdk::combat::hitfx::Watch(4 + i, i < g_recentN ? owned::BodyOf(g_recent[i]) : nullptr);

    sdk::combat::hitfx::Blood bl[16];
    const int n = sdk::combat::hitfx::DrainBlood(bl, 16);
    for (int i = 0; i < n; ++i) {
        const sdk::combat::hitfx::Blood& b = bl[i];
        ++s_native;
        bool aNative = false, tNative = false;
        const uint32_t aRef = RefOf(b.attacker, me, &aNative), tRef = RefOf(b.target, me, &tNative);
        if (!aRef && !tRef) continue;   // a fight between bodies nobody syncs
        ++s_nativeSynced;
        Remember(aRef); Remember(tRef);
        bool sent = false;
        if (Cfg().hitFx && aNative && tRef) {
            net::Event ev; ev.type = wire::kHitFx; ev.netId = 0;
            net::Writer w(ev.data, sizeof(ev.data));
            w.U32(aRef); w.U32(tRef); w.U32(b.weaponType); w.U8(b.a3); w.U8(b.a4); w.U8(b.a5);
            ev.len = (uint8_t)w.size();
            sent = net::PostEvent(net::kAllPeers, ev);
            if (sent) ++s_tx;
        }
        if (Cfg().logHitFx && s_lines < kLineCap) {
            char b1[16], b2[16];
            ++s_lines;
            LOGI("[FX] blood attacker %s%s target %s wt %u a3 %u a4 %u a5 %u weapon %p (scope) %p (HumanGround+8) sent %d host %llu us\n",
                 RefName(aRef, b1), aNative ? " (native)" : "", RefName(tRef, b2), b.weaponType, b.a3, b.a4, b.a5, b.weapon,
                 sdk::combat::hitfx::WeaponOf(sdk::entity::HumanOf(b.attacker)), sent ? 1 : 0, (unsigned long long)net::HostNowUs());
        }
    }
    if (Cfg().logHitFx && nowUs - g_lastCountUs >= kCountUs) {
        g_lastCountUs = nowUs;
        char line[1000]; int k = 0;
        k += sprintf_s(line + k, sizeof(line) - k, "[FX] counts hitT/hitS/otherT/otherS:");
        const char* names[8] = { "self", "puppet", "puppet2", "puppet3", "g0", "g1", "g2", "g3" };
        for (int i = 0; i < 8; ++i) {
            const sdk::combat::hitfx::FxCount c = sdk::combat::hitfx::Counts(i);
            if (i >= 4 && i - 4 < g_recentN) k += sprintf_s(line + k, sizeof(line) - k, " %s=%08X %u/%u/%u/%u", names[i], g_recent[i - 4], c.hitAsTarget, c.hitAsSource, c.otherAsTarget, c.otherAsSource);
            else if (i < 2) k += sprintf_s(line + k, sizeof(line) - k, " %s %u/%u/%u/%u", names[i], c.hitAsTarget, c.hitAsSource, c.otherAsTarget, c.otherAsSource);
        }
        char gs[300]; sdk::combat::hitfx::GetterStats(gs, sizeof(gs));
        sprintf_s(line + k, sizeof(line) - k, " | getters real/empty%s | hitTotal %u native %u synced %u tx %u rx %u replayed %u noBody %u fx %u sound %u set %u host %llu us\n",
                  gs, sdk::combat::hitfx::HitTotal(), s_native, s_nativeSynced, s_tx, s_rx, s_replayed, s_noBody, s_fx, s_sound, s_soundSet,
                  (unsigned long long)net::HostNowUs());
        LOGI("%s", line);
    }
}

}  // namespace

void Init() {
    if (!Cfg().hitFx && !Cfg().logHitFx) return;
    if (!sdk::combat::hitfx::InstallWatch()) { LOGE("[FX] hit FX watch refused (0x01260540 / 0x0182C0F0 differ): HitFx off\n"); return; }
    net::OnEventType(wire::kHitFx, &OnHitFx);
    tick::Register("hitfx", 260, &Tick);
    LOGI("[FX] on: relay %s, counts %s\n", Cfg().hitFx ? "yes" : "no", Cfg().logHitFx ? "yes" : "no");
}

}  // namespace v2::hitfx

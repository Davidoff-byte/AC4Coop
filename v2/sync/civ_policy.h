#pragma once
// [Coop] CivilianRelay (docs/v2/design/civilian-relay.md): the pure decisions of the civilian relay, so the unit tests can
// run them without the engine. sync/owned.cpp applies them to live bodies.
//
// Roles are entity +0x9C >> 3 & 0x3F (EntityDescriptorNPCSubType), names from the engine's own table sub_1406C70
// (decomp/candidates/01406C70.cpp): 0 Any, 1 Guard, 2 Civilian, 3 Thief, 4 Courtesan, 5 Mercenary, 6 Target,
// 7 CityEventBourgeois, 8 CityEventPickpocketeer, 9 CityEventOfficial, 10 Orator, 11 Horse, 12 Nurse,
// 13 Templar achievement, 14 Male present hardsole, 15 Assassin, 16 Harasser, 17 Pirate, 18 Lite, 19 Animal,
// 20 Haytham, 21 Homestead, 22 Drunk, 23 Naval, 24 CartHorse, 25 Criminal, 26 Dealer, 27 Newspaper Boy, 28 Vigilantes.
// The fighter set (npc::IsFighterRole: 1,3,5,6,15,16,17,23,25,28) stays with the guard relay, 4 / 5 with HiredSync.
#include <cstdint>

namespace v2::civ {

// A townsperson the guard relay does not already carry. 0 (Any), 11 / 24 (horses), 13, 20, 21 (story actors) and 19
// (animals: no BhvGenericNPC body, see the design note) are left out.
inline bool IsCivilianRole(int role) {
    switch (role) {
    case 2: case 7: case 8: case 9: case 10: case 12: case 14: case 18: case 22: case 26: case 27: return true;
    default: return false;
    }
}

// [Coop] AnimalRelay: role 19 (Animal). Their bodies carry BhvAnimal (vt 0x02687168), not BhvGenericNPC; see the design note.
inline bool IsAnimalRole(int role) { return role == 19; }

// The roles this relay carries with the two flags.
inline bool IsRelayedRole(int role, bool civilians, bool animals) {
    return (civilians && IsCivilianRole(role)) || (animals && IsAnimalRole(role));
}

// Same lane: a civilian NetId takes a civilian body, an animal NetId an animal body, never across.
inline bool SameLane(int a, int b) {
    return (IsCivilianRole(a) && IsCivilianRole(b)) || (IsAnimalRole(a) && IsAnimalRole(b));
}

inline float Dist2(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

inline bool Near(const float p[3], const float (*players)[3], int n, float r) {
    for (int i = 0; i < n; ++i) if (Dist2(p, players[i]) <= r * r) return true;
    return false;
}

// Host: a civilian body gets a NetId when it stands within radiusM of a remote player (the only copies that need it) and
// fewer than maxN civilian NetIds exist. The host's own player is not a centre: nobody else needs those.
// 2026-12-13 (krys: relay within 400 m; live: 32 saturated at 40 m with 42 allocated): the last quarter of maxN is kept for
// bodies within kNearM of a remote player, so a far crowd cannot take the slots the people beside the guest need.
constexpr float kNearM = 40.0f;
inline bool HostAllocates(const float pos[3], const float (*remote)[3], int nRemote, float radiusM, int haveN, int maxN) {
    if (haveN >= maxN || !Near(pos, remote, nRemote, radiusM)) return false;
    return haveN < maxN - maxN / 4 || Near(pos, remote, nRemote, kNearM);
}

// Host: a civilian NetId of ours is kept while its body is within keepM (radiusM + a margin, so a body at the edge does not
// flap) of a remote player; past it the NetId is removed (kGuardRemoved) and the remote copy gives its body back.
inline bool HostKeeps(const float pos[3], const float (*remote)[3], int nRemote, float keepM) {
    return Near(pos, remote, nRemote, keepM);
}

// Guest: which of its own loose bodies may carry a host NetId of role wantRole. 2 = same class tag within pairM of the
// host's stream; 4 = any body of the same lane within pairM, once anyClassOk (the host's NetId has waited); 9 = no.
inline int PairTier(int wantRole, uint16_t wantArch, uint16_t bodyArch, int bodyRole, float d2, float pairM, bool anyClassOk) {
    if (!SameLane(wantRole, bodyRole) || d2 > pairM * pairM) return 9;
    if (bodyArch && bodyArch == wantArch) return 2;
    return anyClassOk ? 4 : 9;
}

// Guest: one of its own civilians that no host NetId took. Inside the shared area (within radiusM of the host's player)
// it is hidden after graceUs, so the street shows the host's people only; it is shown again once the host's player is
// unknown or farther than radiusM + showMarginM (the margin keeps a body at the edge from flapping).
// 2026-12-13 live (krys, guest 28440: 'they just disappear'; theirs=32 = CivMax, hidden=34, pairs p50 0.0 m): the guest's
// crowd is the host's crowd (same class at 0.0 m), so its unpaired bodies are the host's unnamed civilians whenever the
// host is at CivMax. Never hide then (saturated), never within minFromMeM of the guest's own player (in plain view), and
// radiusM is the area around the host's player where the host has bodies at all (kHideAroundHostM, inside the measured
// ~60 m load radius, docs/v2/re/npc-spawning.md F3), not CivRadiusM.
constexpr float kHideAroundHostM = 40.0f, kHideMinFromMeM = 25.0f;
inline bool GuestHides(uint64_t looseForUs, uint64_t graceUs, bool hostKnown, float d2Host, float radiusM) {
    return hostKnown && looseForUs >= graceUs && d2Host <= radiusM * radiusM;
}
inline bool GuestMayHide(int theirs, int maxN, bool meKnown, float d2Me) {
    return theirs < maxN && meKnown && d2Me > kHideMinFromMeM * kHideMinFromMeM;
}
inline bool GuestShows(bool hostKnown, float d2Host, float radiusM, float showMarginM) {
    const float r = radiusM + showMarginM;
    return !hostKnown || d2Host > r * r;
}

// Civilians stream at half the guard rate: every second 20 Hz scan (10 Hz).
inline bool StreamThisScan(bool civ, uint32_t scanNo) { return !civ || (scanNo & 1u) == 0; }
// 2026-12-13 (CivRadiusM 400): by distance to the nearest remote player, in 20 Hz scans: < 40 m every 2nd (10 Hz),
// < 150 m every 8th (2.5 Hz), else every 20th (1 Hz); the NetId spreads the far tiers over the scans.
inline int StreamPeriod(float d2Remote) { return d2Remote < 40.0f * 40.0f ? 2 : d2Remote < 150.0f * 150.0f ? 8 : 20; }
inline bool StreamCivNow(uint32_t scanNo, uint32_t netId, float d2Remote) {
    const int p = StreamPeriod(d2Remote);
    return p == 2 ? (scanNo & 1u) == 0 : ((scanNo + netId) % (uint32_t)p) == 0;
}
inline float MinDist2(const float p[3], const float (*players)[3], int n) {
    float best = 3.4e38f;
    for (int i = 0; i < n; ++i) { const float d = Dist2(p, players[i]); if (d < best) best = d; }
    return best;
}

// Byte 26 of kGuardSpawned in Guards=2 mode: the civilian / animal role (0 = neither). Older builds stop at byte 25 and
// read none of it; a newer build reads 0 from an older announce.
inline uint8_t AnnounceByte(uint8_t civRole) { return IsCivilianRole(civRole) || IsAnimalRole(civRole) ? civRole : 0; }
inline uint8_t ParseAnnounceByte(uint8_t len, uint8_t b) { return len >= 26 && (IsCivilianRole(b) || IsAnimalRole(b)) ? b : 0; }

// Bandwidth: one kGuard record is 43 B of payload + the record header (net::AddRecord, codec.cpp:42: netId 4, kind 1, mask 2, len 1).
inline uint32_t BytesPerSecond(int civs, int hz) { return (uint32_t)(civs < 0 ? 0 : civs) * (43u + 8u) * (uint32_t)(hz < 0 ? 0 : hz); }

}  // namespace v2::civ

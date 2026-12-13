// [Coop] CivilianRelay: the pure decisions (sync/civ_policy.h). Each check below can fail: the negative cases are the
// same calls with one input moved past its edge.
#include "test.h"
#include "../sync/civ_policy.h"

using namespace v2;

namespace {
bool IsFighterRoleRef(int role) {   // engine/npc.cpp IsFighterRole (v1), kept here so the test does not link the engine
    switch (role) { case 1: case 3: case 5: case 6: case 15: case 16: case 17: case 23: case 25: case 28: return true; default: return false; }
}
}  // namespace

TEST(civ_roles_disjoint_from_guards_and_hire) {
    int civ = 0;
    for (int r = 0; r < 64; ++r) {
        if (!civ::IsCivilianRole(r)) continue;
        ++civ;
        CHECK(!IsFighterRoleRef(r));      // the guard relay keeps its own
        CHECK(r != 4 && r != 5);          // HiredSync keeps courtesans and mercenaries
        CHECK(r != 19 && r != 11 && r != 24);   // animals and horses are not humans of this lane
        CHECK(r <= 28);                   // only names the engine's table has (sub_1406C70)
    }
    CHECK(civ == 11);
    CHECK(civ::IsCivilianRole(2) && civ::IsCivilianRole(8) && civ::IsCivilianRole(27));
    CHECK(!civ::IsCivilianRole(0) && !civ::IsCivilianRole(-1) && !civ::IsCivilianRole(63));
}

TEST(civ_host_allocates_only_near_a_remote_player) {
    const float remote[2][3] = { { 0, 0, 0 }, { 500, 0, 0 } };
    const float nearA[3] = { 39.9f, 0, 0 }, edge[3] = { 40.0f, 0, 0 }, past[3] = { 40.1f, 0, 0 }, nearB[3] = { 480, 10, 0 };
    CHECK(civ::HostAllocates(nearA, remote, 2, 40.0f, 0, 32));
    CHECK(civ::HostAllocates(edge, remote, 2, 40.0f, 0, 32));
    CHECK(!civ::HostAllocates(past, remote, 2, 40.0f, 0, 32));
    CHECK(civ::HostAllocates(nearB, remote, 2, 40.0f, 0, 32));     // any remote player counts
    CHECK(!civ::HostAllocates(nearB, remote, 1, 40.0f, 0, 32));    // ... but only the listed ones
    CHECK(!civ::HostAllocates(nearA, remote, 0, 40.0f, 0, 32));    // no remote player: nobody needs it
    CHECK(civ::HostAllocates(nearA, remote, 2, 40.0f, 31, 32));
    CHECK(!civ::HostAllocates(nearA, remote, 2, 40.0f, 32, 32));   // the cap
}

TEST(civ_host_keep_has_hysteresis) {
    const float remote[1][3] = { { 0, 0, 0 } };
    const float p45[3] = { 45, 0, 0 }, p51[3] = { 0, 51, 0 };
    CHECK(!civ::HostAllocates(p45, remote, 1, 40.0f, 0, 32));   // not named at 45 m ...
    CHECK(civ::HostKeeps(p45, remote, 1, 50.0f));                // ... but kept there once named
    CHECK(!civ::HostKeeps(p51, remote, 1, 50.0f));
}

TEST(civ_pair_tiers) {
    // same class within 40 m: tier 2 at once
    CHECK(civ::PairTier(2, 0x1234, 0x1234, 2, 39.0f * 39.0f, 40.0f, false) == 2);
    // another class: only once the NetId waited
    CHECK(civ::PairTier(2, 0x1234, 0x5678, 2, 10.0f, 40.0f, false) == 9);
    CHECK(civ::PairTier(2, 0x1234, 0x5678, 2, 10.0f, 40.0f, true) == 4);
    // too far, or not a civilian body, never
    CHECK(civ::PairTier(2, 0x1234, 0x1234, 2, 41.0f * 41.0f, 40.0f, true) == 9);
    CHECK(civ::PairTier(2, 0x1234, 0x1234, 1, 1.0f, 40.0f, true) == 9);    // a guard body
    CHECK(civ::PairTier(2, 0x1234, 0x1234, 4, 1.0f, 40.0f, true) == 9);    // a courtesan (HiredSync's)
    // an unknown class tag (0) on the body matches nothing by class
    CHECK(civ::PairTier(2, 0, 0, 2, 1.0f, 40.0f, false) == 9);
    CHECK(civ::PairTier(2, 0, 0, 2, 1.0f, 40.0f, true) == 4);
    // same class always ranks above any civilian
    CHECK(civ::PairTier(2, 7, 7, 2, 30.0f * 30.0f, 40.0f, true) < civ::PairTier(2, 7, 8, 2, 1.0f, 40.0f, true));
}

TEST(civ_guest_hide_and_show) {
    const float r = 40.0f;
    CHECK(civ::GuestHides(3000000, 3000000, true, 39.0f * 39.0f, r));
    CHECK(!civ::GuestHides(2999999, 3000000, true, 39.0f * 39.0f, r));   // the grace: a host NetId may still take it
    CHECK(!civ::GuestHides(9000000, 3000000, true, 41.0f * 41.0f, r));   // outside the shared area: our own crowd
    CHECK(!civ::GuestHides(9000000, 3000000, false, 0.0f, r));           // host position unknown: nothing hidden
    CHECK(!civ::GuestShows(true, 54.0f * 54.0f, r, 15.0f));              // hysteresis: still hidden at 54 m
    CHECK(civ::GuestShows(true, 56.0f * 56.0f, r, 15.0f));
    CHECK(civ::GuestShows(false, 0.0f, r, 15.0f));                       // host gone: everything shown
    // no position is both hidden-worthy and shown
    for (float d = 0; d < 80.0f; d += 0.5f)
        CHECK(!(civ::GuestHides(5000000, 3000000, true, d * d, r) && civ::GuestShows(true, d * d, r, 15.0f)));
}

TEST(civ_stream_rate_and_wire) {
    int civSent = 0, guardSent = 0;
    for (uint32_t s = 0; s < 20; ++s) { civSent += civ::StreamThisScan(true, s); guardSent += civ::StreamThisScan(false, s); }
    CHECK(civSent == 10 && guardSent == 20);   // 10 Hz vs 20 Hz over one second of 20 Hz scans
    CHECK(civ::AnnounceByte(2) == 2 && civ::AnnounceByte(1) == 0 && civ::AnnounceByte(19) == 19 && civ::AnnounceByte(11) == 0);
    CHECK(civ::ParseAnnounceByte(26, 2) == 2);
    CHECK(civ::ParseAnnounceByte(25, 2) == 0);    // an older build's 25-byte announce carries no civilian byte
    CHECK(civ::ParseAnnounceByte(26, 1) == 0);    // a non-civilian role on the wire is not a civilian
    CHECK(civ::BytesPerSecond(32, 10) == 32u * 51u * 10u);
    CHECK(civ::BytesPerSecond(32, 10) <= 20000u);   // the CivMax default stays under 20 KB/s
    CHECK(civ::BytesPerSecond(-1, 10) == 0);
}

TEST(civ_animal_lane) {
    CHECK(civ::IsAnimalRole(19) && !civ::IsAnimalRole(2) && !civ::IsAnimalRole(11) && !civ::IsAnimalRole(24));
    CHECK(civ::IsRelayedRole(2, true, false) && !civ::IsRelayedRole(19, true, false));
    CHECK(civ::IsRelayedRole(19, false, true) && !civ::IsRelayedRole(2, false, true));
    CHECK(!civ::IsRelayedRole(1, true, true) && !civ::IsRelayedRole(4, true, true));
    // lanes never cross, not even after the wait
    CHECK(civ::PairTier(19, 7, 7, 2, 1.0f, 40.0f, true) == 9);     // an animal NetId, a civilian body
    CHECK(civ::PairTier(2, 7, 7, 19, 1.0f, 40.0f, true) == 9);     // a civilian NetId, an animal body
    CHECK(civ::PairTier(19, 7, 7, 19, 1.0f, 40.0f, false) == 2);
    CHECK(civ::PairTier(19, 7, 8, 19, 1.0f, 40.0f, true) == 4);
    CHECK(civ::ParseAnnounceByte(26, 19) == 19 && civ::ParseAnnounceByte(25, 19) == 0);
}

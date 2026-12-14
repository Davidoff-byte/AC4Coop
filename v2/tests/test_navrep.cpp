#include "test.h"
#include "../engine/navrep_policy.h"

#include <cmath>

using v2::navrep::SpeedClass;

TEST(navrep_rest) {
    CHECK(SpeedClass(0.0f, 0.0f, 0.0f, 0.2f) == 1);    // resting peer, inside 0.4 m: Stop
    CHECK(SpeedClass(0.1f, 0.0f, 0.0f, 1.5f) == 4);    // resting peer, 1.5 m away: Regular toward it
    CHECK(SpeedClass(NAN, 0.0f, 0.0f, 0.1f) == 1);     // NaN speed treated as rest
}

TEST(navrep_bands_and_catchup) {
    CHECK(SpeedClass(1.5f, 0.0f, 1.5f, 0.3f) == 4);    // walk
    CHECK(SpeedClass(3.5f, 0.0f, 3.5f, 0.3f) == 7);    // run
    CHECK(SpeedClass(5.5f, 0.0f, 5.5f, 0.3f) == 8);    // sprint
    CHECK(SpeedClass(1.5f, 1.0f, 1.5f, 1.0f) == 5);    // > 0.8 m behind: +1
    CHECK(SpeedClass(1.5f, 2.5f, 1.5f, 2.5f) == 6);    // > 2 m behind: +2
    CHECK(SpeedClass(3.5f, -0.8f, 3.5f, 0.8f) == 6);   // ahead by 0.8 m: -1
    CHECK(SpeedClass(5.5f, 3.0f, 5.5f, 3.0f) == 8);    // clamped at Fastest
}

TEST(navrep_start_boost) {
    CHECK(SpeedClass(1.5f, 0.0f, 0.2f, 0.5f) == 8);    // we are still standing while the peer walks: Fastest
    CHECK(SpeedClass(0.8f, 0.0f, 0.2f, 0.5f) == 4);    // peer below 1 m/s: no boost
}

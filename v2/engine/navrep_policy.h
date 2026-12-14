#pragma once
// [Coop] NavReplica speed-class policy (engine/puppet_drive.cpp DriveNav). Pure code, unit-tested offline
// (tests/test_navrep.cpp). Thresholds from v1 NativeReplica v7 (docs/design/native-replica.md); the peer-speed bands are
// this port's own (v1 used the peer's packet intention) and are UNVERIFIED until the PoC run.
namespace v2::navrep {

// NavigationSpeed values (engine/movesdk.h Speed): 1 Stop, 2 Slowest, 4 Regular, 7 VeryFast, 8 Fastest.
constexpr float kStopM = 0.4f;   // v1: Stop within 0.4 m of a resting peer

// peerSpd, ownSpd: planar m/s; along: error along the peer's motion (m, + = we are behind); err: planar error (m).
inline int SpeedClass(float peerSpd, float along, float ownSpd, float err) {
    if (!(peerSpd >= 0.0f)) peerSpd = 0.0f;   // NaN-safe
    if (peerSpd < 0.3f) return err < kStopM ? 1 : 4;
    int c = peerSpd < 2.5f ? 4 : peerSpd < 4.5f ? 7 : 8;
    if (along > 2.0f) c += 2; else if (along > 0.8f) c += 1; else if (along < -0.6f) c -= 1;
    if (ownSpd < 1.0f && peerSpd > 1.0f) c = 8;   // v1: Fastest while the replica is starting
    return c < 2 ? 2 : c > 8 ? 8 : c;
}

}  // namespace v2::navrep

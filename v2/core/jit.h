// core/jit.h: the A1 smoothness metric on a sequence of positions (v1 [ShipSmooth]): a frame is "over" when the second
// difference of position exceeds 15 m/s^2. Used by sync/ships (AI hulls) and sync/peership (the ghost); the judges parse
// the counts these feed. Pure, no I/O.
#pragma once
#include <cstdint>
#include <cstring>

namespace v2 {

struct Jit { float p0[3] = {}, p1[3] = {}; uint64_t t0 = 0, t1 = 0; int hist = 0; };

// Feeds position a at time tUs. Returns true (and sets *over, *step2 = squared step from the last position) once three
// samples with increasing times are in.
inline bool JitStep(Jit& j, const float a[3], uint64_t tUs, bool* over, float* step2) {
    bool have = false;
    if (j.hist >= 2 && tUs > j.t1 && j.t1 > j.t0) {
        const float dt1 = (float)(tUs - j.t1) / 1e6f, dt0 = (float)(j.t1 - j.t0) / 1e6f;
        float acc2 = 0;
        for (int k = 0; k < 3; ++k) { const float v1 = (a[k] - j.p1[k]) / dt1, v0 = (j.p1[k] - j.p0[k]) / dt0; const float ak = (v1 - v0) / ((dt1 + dt0) * 0.5f); acc2 += ak * ak; }
        *over = acc2 > 225.0f;
        *step2 = (a[0] - j.p1[0]) * (a[0] - j.p1[0]) + (a[1] - j.p1[1]) * (a[1] - j.p1[1]) + (a[2] - j.p1[2]) * (a[2] - j.p1[2]);
        have = true;
    }
    memcpy(j.p0, j.p1, sizeof(j.p0)); j.t0 = j.t1; memcpy(j.p1, a, sizeof(j.p1)); j.t1 = tUs; if (j.hist < 2) ++j.hist;
    return have;
}

}  // namespace v2

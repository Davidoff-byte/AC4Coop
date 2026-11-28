#include "test.h"
#include "../engine/HookMath.h"

#include <cmath>

// docs/v2/design/phase2-foot.md: v1 noted that FromMatrix/ToMatrix "rotated the puppet 90 deg" (phase1.cpp:17029-17034)
// and interpolated matrix rows instead. FromMatrix's signs were fixed on 2026-11-20 (HookMath.cpp:136-139). These
// tests settle offline whether a quaternion survives the round trip, against the engine's row-vector convention
// (translation in row 4, v' = v * M).
using namespace HookMath;

namespace {
float MaxDiff(const Transform& a, const Transform& b) {
    const float* p = &a.M11; const float* q = &b.M11; float m = 0;
    for (int i = 0; i < 16; ++i) { if (i == 3 || i == 7 || i == 11 || i >= 12) continue; m = fmaxf(m, fabsf(p[i] - q[i])); }
    return m;
}
// Row-vector rotations, written out by hand (not via ToMatrix).
Transform RotZ(float t) { Transform m; m.M11 = cosf(t); m.M12 = sinf(t); m.M21 = -sinf(t); m.M22 = cosf(t); return m; }
Transform RotX(float t) { Transform m; m.M22 = cosf(t); m.M23 = sinf(t); m.M32 = -sinf(t); m.M33 = cosf(t); return m; }
Transform RotY(float t) { Transform m; m.M11 = cosf(t); m.M13 = -sinf(t); m.M31 = sinf(t); m.M33 = cosf(t); return m; }
}  // namespace

TEST(hookmath_closed_form_yaw) {
    // A yaw of 90 deg about z: q = (0, 0, sin 45, cos 45), and the row-vector matrix maps x -> y.
    Quaternion q; q.z = sinf(0.7853982f); q.w = cosf(0.7853982f);
    Transform m; ToMatrix(&q, &m);
    CHECK(MaxDiff(m, RotZ(1.5707964f)) < 1e-6f);
    Quaternion back; FromMatrix(&m, &back);
    CHECK(fabsf(back.z - q.z) < 1e-6f && fabsf(back.w - q.w) < 1e-6f && fabsf(back.x) < 1e-6f && fabsf(back.y) < 1e-6f);
}

TEST(hookmath_matrix_roundtrip_all_branches) {
    // Hand-built rotations through every branch of FromMatrix (trace > 0, and the M11 / M22 / M33 largest cases):
    // FromMatrix then ToMatrix must give the same matrix back.
    Rng rng(9);
    float worst = 0;
    int n = 0;
    for (int i = 0; i < 20000; ++i) {
        const float a = (rng.Below(100000) / 100000.0f) * 6.2831853f, b = (rng.Below(100000) / 100000.0f) * 6.2831853f,
                    c = (rng.Below(100000) / 100000.0f) * 6.2831853f;
        Transform m = Multiply(Multiply(RotX(a), RotY(b)), RotZ(c));
        m.M41 = 10; m.M42 = -20; m.M43 = 30;
        Quaternion q; FromMatrix(&m, &q);
        Transform r; r.M41 = 10; r.M42 = -20; r.M43 = 30; ToMatrix(&q, &r);
        worst = fmaxf(worst, MaxDiff(m, r)); ++n;
    }
    CHECK(worst < 1e-4f);
    // The 180-degree cases (trace = -1) where w ~ 0.
    const Transform flips[] = { RotX(3.1415927f), RotY(3.1415927f), RotZ(3.1415927f) };
    for (const Transform& f : flips) { Transform m = f; Quaternion q; FromMatrix(&m, &q); Transform r; ToMatrix(&q, &r); CHECK(MaxDiff(m, r) < 1e-4f); }
    std::printf("  %d rotations: worst element error %.2e\n", n, worst);
}

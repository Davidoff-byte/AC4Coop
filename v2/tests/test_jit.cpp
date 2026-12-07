#include "test.h"
#include "../core/jit.h"

using namespace v2;

// 8 m/s along x at 60 fps: no frame over 15 m/s^2.
TEST(jit_constant_velocity_never_over) {
    Jit j; int have = 0, over = 0;
    for (int i = 0; i < 120; ++i) {
        const float p[3] = { 8.0f * i / 60.0f, 0, 0 };
        bool o = false; float s2 = 0;
        if (JitStep(j, p, (uint64_t)i * 16667, &o, &s2)) { ++have; over += o ? 1 : 0; }
    }
    CHECK(have == 118);
    CHECK(over == 0);
}

// One 5 mm sideways step at 60 fps is a 15 m/s^2+ second difference (the 4 mm bar): that frame and the next are over.
TEST(jit_small_step_counts_over) {
    Jit j; int over = 0; float lastStep2 = 0;
    for (int i = 0; i < 10; ++i) {
        const float p[3] = { 8.0f * i / 60.0f, i == 5 ? 0.005f : 0.0f, 0 };
        bool o = false; float s2 = 0;
        if (JitStep(j, p, (uint64_t)i * 16667, &o, &s2)) { over += o ? 1 : 0; if (i == 5) lastStep2 = s2; }
    }
    CHECK(over >= 2);
    CHECK(lastStep2 > 0.0f);
}

// Times that do not increase give no sample.
TEST(jit_needs_increasing_times) {
    Jit j; bool o = false; float s2 = 0;
    const float p[3] = { 0, 0, 0 };
    CHECK(!JitStep(j, p, 100, &o, &s2));
    CHECK(!JitStep(j, p, 200, &o, &s2));
    CHECK(!JitStep(j, p, 200, &o, &s2));   // t == t1
    CHECK(!JitStep(j, p, 300, &o, &s2));   // the repeated time is still in the window (t0 == t1)
    CHECK(JitStep(j, p, 400, &o, &s2));
}

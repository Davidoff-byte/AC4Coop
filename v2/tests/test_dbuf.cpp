#include "test.h"
#include "../core/dbuf.h"
#include <atomic>
#include <chrono>
#include <thread>

using namespace v2;

namespace {
struct Snap { uint32_t v[32]; int n; };
}

TEST(dbuf_reader_sees_published) {
    DoubleBuf<Snap> d;
    { Snap& s = d.BeginWrite(); s.n = 3; for (int i = 0; i < 32; ++i) s.v[i] = 7; } d.Publish();
    DoubleBuf<Snap>::Reader r(d);
    CHECK(r->n == 3 && r->v[0] == 7 && r->v[31] == 7);
}

// A reader that stalls on a buffer: the writer's next write into that buffer waits for it (the bug the audit found:
// the plain flip let the writer refill a buffer a stalled reader was still scanning).
TEST(dbuf_writer_waits_for_stalled_reader) {
    DoubleBuf<Snap> d;
    { Snap& s = d.BeginWrite(); s.n = 1; } d.Publish();               // buffer B is live
    std::atomic<int> stage{0};
    std::thread w;
    {
        DoubleBuf<Snap>::Reader r(d);                                  // holds B
        w = std::thread([&] {
            { Snap& s = d.BeginWrite(); s.n = 2; } d.Publish();        // fills A: free
            stage.store(1);
            Snap& s = d.BeginWrite();                                  // B again: must wait for r
            stage.store(2);
            s.n = 3; d.Publish();
        });
        for (int i = 0; i < 200 && stage.load() < 1; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        CHECK(stage.load() == 1);                                      // still waiting while the reader holds B
        CHECK(r->n == 1);                                              // and B is untouched
    }
    w.join();
    CHECK(stage.load() == 2);
    DoubleBuf<Snap>::Reader r2(d);
    CHECK(r2->n == 3);
}

// Writer and two readers race: every snapshot a reader sees is whole (all 32 values from one publish).
TEST(dbuf_no_torn_reads) {
    DoubleBuf<Snap> d;
    std::atomic<bool> stop{false};
    std::atomic<uint32_t> torn{0}, reads{0};
    auto reader = [&] {
        while (!stop.load()) {
            DoubleBuf<Snap>::Reader r(d);
            const uint32_t first = r->v[0];
            for (int i = 1; i < 32; ++i) if (r->v[i] != first) { torn.fetch_add(1); break; }
            reads.fetch_add(1);
        }
    };
    std::thread r1(reader), r2(reader);
    for (uint32_t g = 1; g <= 200000; ++g) { Snap& s = d.BeginWrite(); for (int i = 0; i < 32; ++i) s.v[i] = g; s.n = 32; d.Publish(); }
    stop.store(true);
    r1.join(); r2.join();
    CHECK(torn.load() == 0);
    CHECK(reads.load() > 0);
}

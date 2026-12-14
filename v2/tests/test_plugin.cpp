// sdk/plugin.h: the drop-in plugin registry.
#include "test.h"
#include "../sdk/plugin.h"

using namespace v2::sdk::plugin;

namespace {
int g_a = 0, g_b = 0;
void A() { ++g_a; }
void B() { ++g_b; }
}  // namespace

TEST(plugin_runs_each_once_in_order) {
    static Registry r;
    r = Registry();
    g_a = g_b = 0;
    CHECK(r.Add("a", &A) && r.Add("b", &B));
    char order[4] = {}; int k = 0;
    CHECK(r.InitAll([&](const char* n) { order[k++] = n[0]; }) == 2);
    CHECK(order[0] == 'a' && order[1] == 'b');
    CHECK(g_a == 1 && g_b == 1);
    CHECK(r.InitAll([](const char*) {}) == 0);        // a second call runs nothing again
    CHECK(g_a == 1 && g_b == 1);
}

TEST(plugin_refuses_null_and_overflow) {
    static Registry r;
    r = Registry();
    CHECK(!r.Add(nullptr, &A) && !r.Add("x", nullptr));
    for (int i = 0; i < Registry::kMax; ++i) CHECK(r.Add("p", &A));
    CHECK(!r.Add("one too many", &A));
    CHECK(r.Count() == Registry::kMax && r.Refused() == 3);
}

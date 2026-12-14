// engine/coopclass.h: a co-op class is the base vtable with the update slot overridden; adoption swaps one object's
// vtable pointer. A fake "engine" calls slot 14 through each object's own vtable, the way the game updates a body.
#include "test.h"
#include "../engine/coopclass.h"

#include <cstdint>

using namespace v2::engine::coopclass;

namespace {
int g_baseUpdates = 0, g_coopUpdates = 0, g_other = 0;
void* g_lastSelf = nullptr;

void __fastcall BaseUpdate(void* self, void*) { ++g_baseUpdates; g_lastSelf = self; }
void __fastcall BaseOther(void*, void*) { ++g_other; }
uint32_t g_baseTable[1 + 6];   // [vt[-1], 6 slots]
const uint32_t* BaseVt() { return g_baseTable + 1; }

void __fastcall CoopUpdate(void* self, void*) {
    ((void(__fastcall*)(void*, void*))BaseVt()[4])(self, nullptr);   // the engine's update first
    ++g_coopUpdates;
}

struct FakeBody { uint32_t vt; int hp; };
void EngineUpdate(FakeBody* b) {   // what the game does: call slot 4 (here) through the object's own vtable
    const uint32_t* vt = (const uint32_t*)(uintptr_t)b->vt;
    ((void(__fastcall*)(void*, void*))vt[4])(b, nullptr);
}
void Reset() {
    g_baseTable[0] = 0xC0FFEE00u;
    for (int i = 1; i <= 6; ++i) g_baseTable[i] = (uint32_t)(uintptr_t)&BaseOther;
    g_baseTable[1 + 4] = (uint32_t)(uintptr_t)&BaseUpdate;
    g_baseUpdates = g_coopUpdates = g_other = 0; g_lastSelf = nullptr;
}
}  // namespace

TEST(coopclass_build_vtable) {
    Reset();
    uint32_t table[1 + 6] = {};
    uint32_t* vt = BuildVtable(BaseVt(), 6, 4, (uint32_t)(uintptr_t)&CoopUpdate, table);
    CHECK(vt == table + 1);
    CHECK(table[0] == 0xC0FFEE00u);                        // vt[-1] kept
    for (unsigned i = 0; i < 6; ++i)
        CHECK(vt[i] == (i == 4 ? (uint32_t)(uintptr_t)&CoopUpdate : BaseVt()[i]));   // only the update slot differs
    CHECK(BaseVt()[4] == (uint32_t)(uintptr_t)&BaseUpdate);   // the base table is not touched
}

TEST(coopclass_adopt_runs_engine_then_coop_only_for_that_body) {
    Reset();
    static uint32_t table[1 + 6];
    const uint32_t cls = (uint32_t)(uintptr_t)BuildVtable(BaseVt(), 6, 4, (uint32_t)(uintptr_t)&CoopUpdate, table);
    const uint32_t base = (uint32_t)(uintptr_t)BaseVt();
    FakeBody a{ base, 1 }, b{ base, 2 };
    EngineUpdate(&a); EngineUpdate(&b);
    CHECK(g_baseUpdates == 2 && g_coopUpdates == 0);
    CHECK(SwapVptr(&a, base, cls));                        // adopt a
    CHECK(!SwapVptr(&a, base, cls));                       // twice: it no longer holds the base
    EngineUpdate(&a); EngineUpdate(&b);
    CHECK(g_baseUpdates == 4 && g_coopUpdates == 1);       // a: engine + co-op; b: engine only
    CHECK(g_lastSelf == &b);
    ((void(__fastcall*)(void*, void*))((const uint32_t*)(uintptr_t)a.vt)[0])(&a, nullptr);   // any other slot: the base's
    CHECK(g_other == 1);
    CHECK(SwapVptr(&a, cls, base));                        // release
    EngineUpdate(&a);
    CHECK(g_baseUpdates == 5 && g_coopUpdates == 1);
    FakeBody c{ 0x12345678u, 3 };                          // another class's table: left alone
    CHECK(!SwapVptr(&c, base, cls) && c.vt == 0x12345678u);
}

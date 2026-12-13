#include "test.h"
#include "../engine/sigscan.h"
#include "../engine/movesdk_sigs.h"

#include <cstring>

using namespace v2::sig;

TEST(sigscan_parse) {
    Pattern p = Parse("53 8B ? 04 ??");
    CHECK(p.ok && p.len == 5);
    CHECK(!p.any[0] && p.bytes[0] == 0x53 && p.any[2] && p.any[4] && p.bytes[3] == 0x04);
    CHECK(!Parse("").ok);          // nothing to match
    CHECK(!Parse("? ??").ok);      // wildcards only
    CHECK(!Parse("5").ok);         // half a byte
    CHECK(!Parse("5G").ok);        // not hex
    CHECK(!Parse("538B").ok);      // tokens must be separated
}

TEST(sigscan_find_unique_and_ambiguous) {
    const uint8_t mem[] = { 0x90, 0x55, 0x8B, 0xEC, 0x56, 0x90, 0x55, 0x8B, 0xEC, 0x57, 0xC3 };
    size_t at = 999;
    CHECK(Find(mem, sizeof(mem), Parse("55 8B EC 57"), &at) == 1 && at == 6);
    CHECK(Find(mem, sizeof(mem), Parse("55 8B EC ?"), &at) == 2 && at == 1);   // two hits: not unique
    CHECK(Find(mem, sizeof(mem), Parse("55 8B EC 58"), &at) == 0);
    CHECK(Find(mem, sizeof(mem), Parse("57 C3"), &at) == 1 && at == 9);       // match ending at the last byte
    CHECK(Find(mem, sizeof(mem), Parse("C3 00"), &at) == 0);                  // would run past the end
}

// The gate's own patterns (engine/movesdk_sigs.h) must parse; a typo there would silently disable the SDK.
TEST(sigscan_sdk_patterns_parse) {
    for (const auto& e : v2::engine::movesdk::kEntries) {
        const Pattern p = Parse(e.pattern);
        CHECK(p.ok);
        CHECK(p.len >= 8);   // shortest row (SetDirection) is 8 bytes
    }
}

// AC4Hotswap item matching (hotswap/hs_match.h): the [Dev] GiveItem / Outfit triggers and the test bridge pick rows with it.
#include "test.h"
#include "../../hotswap/hs_match.h"

namespace {
const hs::MatchRow kRows[] = {
    {"pirate cloak", 0xFFE21468u, 0x26},
    {"stealth outfit", 0xFFE214D8u, 0x26},
    {"pistol swords", 0x31B2FC54u, 2},
    {"Ezio's swords", 0x31B2FC4Cu, 2},
    {"Pirate captain outfit", 0xFFE21470u, 0x26},
    {"", 0x22222222u, 9},
};
const int kN = (int)(sizeof kRows / sizeof kRows[0]);
}  // namespace

TEST(hsmatch_exact_name_any_case) {
    CHECK(hs::MatchItem(kRows, kN, "ezio's swords") == 3);
    CHECK(hs::MatchItem(kRows, kN, "  EZIO'S SWORDS \r\n") == 3);
    CHECK(hs::MatchItem(kRows, kN, "pirate captain outfit", 0x26) == 4);
}
TEST(hsmatch_exact_beats_substring) {
    // "pirate cloak" is also a substring candidate of nothing else; "swords" is a substring of two rows: first one wins
    CHECK(hs::MatchItem(kRows, kN, "swords") == 2);
    CHECK(hs::MatchItem(kRows, kN, "pirate") == 0);
    CHECK(hs::MatchItem(kRows, kN, "captain") == 4);
}
TEST(hsmatch_hex_data) {
    CHECK(hs::MatchItem(kRows, kN, "31B2FC4C") == 3);
    CHECK(hs::MatchItem(kRows, kN, "0x31b2fc4c") == 3);
    CHECK(hs::MatchItem(kRows, kN, "FFE214D8", 0x26) == 1);
    CHECK(hs::MatchItem(kRows, kN, "FFE214D8", 2) == -1);   // category filter applies to hex too
    CHECK(hs::MatchItem(kRows, kN, "DEADBEEF") == -1);      // a hex key no row has: no name fallback hit either
}
TEST(hsmatch_category_and_misses) {
    CHECK(hs::MatchItem(kRows, kN, "swords", 0x26) == -1);
    CHECK(hs::MatchItem(kRows, kN, "outfit", 0x26) == 1);
    CHECK(hs::MatchItem(kRows, kN, "") == -1);
    CHECK(hs::MatchItem(kRows, kN, "   ") == -1);
    CHECK(hs::MatchItem(kRows, kN, nullptr) == -1);
    CHECK(hs::MatchItem(kRows, kN, "blackbeard") == -1);
    CHECK(hs::MatchItem(kRows, 0, "pirate") == -1);
}

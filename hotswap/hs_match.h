#pragma once
// AC4Hotswap item matching, pure (no engine, no Windows): used by the panel's test bridge and the co-op [Dev] give
// triggers, tested in v2/tests/test_hsmatch.cpp.
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <string>

namespace hs {

struct MatchRow { const char* name; uint32_t data; int cat; };

// The query: a hex row key ("31B2FC4C", "0x31B2FC4C"; any value > 0x10000) matches that row's data exactly; otherwise
// the game name, case-insensitive: an exact name first, then the first row whose name contains the query. `cat` >= 0
// keeps only rows of that Category. Returns the row index, or -1.
inline int MatchItem(const MatchRow* rows, int n, const char* query, int cat = -1) {
    if (!query) return -1;
    while (*query == ' ') ++query;
    std::string q(query);
    while (!q.empty() && (q.back() == ' ' || q.back() == '\r' || q.back() == '\n')) q.pop_back();
    if (q.empty()) return -1;
    {
        const char* s = q.c_str();
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
        char* end = nullptr;
        const unsigned long v = std::strtoul(s, &end, 16);
        if (end && *end == 0 && end != s && v > 0x10000)
            for (int i = 0; i < n; ++i) if (rows[i].data == (uint32_t)v && (cat < 0 || rows[i].cat == cat)) return i;
    }
    auto low = [](std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; };
    const std::string lq = low(q);
    for (int i = 0; i < n; ++i)
        if ((cat < 0 || rows[i].cat == cat) && rows[i].name && low(rows[i].name) == lq) return i;
    for (int i = 0; i < n; ++i)
        if ((cat < 0 || rows[i].cat == cat) && rows[i].name && low(rows[i].name).find(lq) != std::string::npos) return i;
    return -1;
}

}  // namespace hs

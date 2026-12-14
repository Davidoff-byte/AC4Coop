#pragma once
// Byte signatures with wildcards (IDA style "53 8B ? 04"), for the movement SDK's entry gate (engine/movesdk.cpp).
// Pure code: no engine access, unit-tested offline (tests/test_sigscan.cpp).
#include <cstddef>
#include <cstdint>

namespace v2::sig {

constexpr size_t kMaxSig = 128;

struct Pattern {
    uint8_t bytes[kMaxSig];
    bool    any[kMaxSig];   // true = wildcard
    size_t  len = 0;
    bool    ok = false;     // parsed, at least one fixed byte, no syntax error
};

inline int HexNib(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Tokens separated by spaces: two hex digits, or "?" / "??" for a wildcard byte.
inline Pattern Parse(const char* s) {
    Pattern p;
    size_t fixed = 0;
    while (s && *s) {
        while (*s == ' ') ++s;
        if (!*s) break;
        if (p.len >= kMaxSig) return Pattern{};
        if (*s == '?') {
            ++s; if (*s == '?') ++s;
            p.any[p.len] = true; p.bytes[p.len] = 0; ++p.len;
        } else {
            const int hi = HexNib(s[0]), lo = s[0] ? HexNib(s[1]) : -1;
            if (hi < 0 || lo < 0) return Pattern{};
            s += 2;
            p.any[p.len] = false; p.bytes[p.len] = (uint8_t)(hi << 4 | lo); ++p.len; ++fixed;
        }
        if (*s && *s != ' ') return Pattern{};
    }
    p.ok = fixed > 0;
    return p;
}

inline bool MatchAt(const uint8_t* mem, const Pattern& p) {
    for (size_t i = 0; i < p.len; ++i)
        if (!p.any[i] && mem[i] != p.bytes[i]) return false;
    return true;
}

// Scans [base, base+size). Returns the number of matches (stops counting at 2) and the first match offset.
inline int Find(const uint8_t* base, size_t size, const Pattern& p, size_t* first) {
    if (!p.ok || size < p.len) return 0;
    int n = 0;
    for (size_t i = 0; i + p.len <= size; ++i) {
        if (MatchAt(base + i, p)) {
            if (n == 0 && first) *first = i;
            if (++n >= 2) break;
        }
    }
    return n;
}

}  // namespace v2::sig

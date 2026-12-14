"""Refactor oracle: are two builds of the ASI the same machine code?

    py -3.14 tools/text_identity.py A.asi B.asi        exit 0 = PASS (.text identical), 1 = FAIL

A pure API move (forwarders, renames, header-only wrappers) must not change what the game runs. The build is
/Brepro + LTCG, so two builds of the same code give the same .text; the commit / tree strings live in .rdata and are
compared only for their size (a refactor that moves data would show there). Prints the first differing offset on FAIL.
"""
from __future__ import annotations

import hashlib
import struct
import sys


def sections(path: str) -> dict[str, bytes]:
    b = open(path, "rb").read()
    pe = struct.unpack_from("<I", b, 0x3C)[0]
    if b[pe:pe + 4] != b"PE\0\0":
        raise SystemExit(f"{path}: not a PE file")
    n = struct.unpack_from("<H", b, pe + 6)[0]
    opt = struct.unpack_from("<H", b, pe + 20)[0]
    out = {}
    for i in range(n):
        o = pe + 24 + opt + 40 * i
        name = b[o:o + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, _va, rsize, raw = struct.unpack_from("<IIII", b, o + 8)
        out[name] = b[raw:raw + min(vsize, rsize) if vsize else rsize]
    return out


def pe_info(path: str):
    b = open(path, "rb").read()
    pe = struct.unpack_from("<I", b, 0x3C)[0]
    n = struct.unpack_from("<H", b, pe + 6)[0]
    opt = struct.unpack_from("<H", b, pe + 20)[0]
    base = struct.unpack_from("<I", b, pe + 24 + 28)[0]
    secs = []
    for i in range(n):
        o = pe + 24 + opt + 40 * i
        name = b[o:o + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, va, rsize, raw = struct.unpack_from("<IIII", b, o + 8)
        secs.append((name, base + va, b[raw:raw + min(vsize, rsize)]))
    relocs = set()
    rel = next((s for s in secs if s[0] == ".reloc"), None)
    if rel:
        d, o = rel[2], 0
        while o + 8 <= len(d):
            page, size = struct.unpack_from("<II", d, o)
            if size < 8:
                break
            for k in range(8, size, 2):
                e = struct.unpack_from("<H", d, o + k)[0]
                if e >> 12 == 3:
                    relocs.add(base + page + (e & 0xFFF))
            o += size
    return secs, relocs


def read_map(path: str) -> dict[int, list[str]]:
    import re
    syms: dict[int, list[str]] = {}
    for line in open(path, encoding="latin-1"):
        m = re.match(r"\s*([0-9a-f]{4}):([0-9a-f]{8})\s+(\S+)\s+([0-9a-f]{8})\s", line)
        if m and m.group(1) != "0000":
            syms.setdefault(int(m.group(4), 16), []).append(m.group(3))
    return syms


def functions(asi: str, mapf: str):
    """name -> normalized body: absolute pointers (relocations) and rel32 call/jmp targets become symbol tokens, so a
    pure layout change (the linker placing the same functions in another order) compares equal."""
    import bisect
    secs, relocs = pe_info(asi)
    syms = read_map(mapf)
    addrs = sorted(syms)
    text = next(s for s in secs if s[0] == ".text")
    t0, tb = text[1], text[2]
    starts = [a for a in addrs if t0 <= a < t0 + len(tb)]

    def name_at(v: int):
        i = bisect.bisect_right(addrs, v) - 1
        return None if i < 0 else (min(syms[addrs[i]]), v - addrs[i])

    def token(v: int):
        # both readings: the symbol holding v, and the symbol holding v - 1 (a one-past-the-end pointer of an array
        # belongs to the array, not to whatever the linker put after it)
        return frozenset(x for x in (name_at(v), (lambda r: r and (r[0], r[1] + 1))(name_at(v - 1))) if x)

    out = {}
    for k, a in enumerate(starts):
        end = starts[k + 1] if k + 1 < len(starts) else t0 + len(tb)
        body = tb[a - t0:end - t0]
        norm, i = [], 0
        while i < len(body):
            va = a + i
            if va in relocs and i + 4 <= len(body):
                norm.append(token(struct.unpack_from("<I", body, i)[0])); i += 4; continue
            if body[i] in (0xE8, 0xE9) and i + 5 <= len(body) and not any((va + j) in relocs for j in range(1, 5)):
                tgt = (va + 5 + struct.unpack_from("<i", body, i + 1)[0]) & 0xFFFFFFFF
                if tgt in syms and not (a <= tgt < end):
                    norm.append(body[i]); norm.append(token(tgt)); i += 5; continue
            norm.append(body[i]); i += 1
        out[min(syms[a])] = norm
    return out


def main_map(a_asi, a_map, b_asi, b_map) -> int:
    fa, fb = functions(a_asi, a_map), functions(b_asi, b_map)
    only_a = sorted(set(fa) - set(fb)); only_b = sorted(set(fb) - set(fa))
    def same(x, y):
        return len(x) == len(y) and all(p == q if isinstance(p, int) or isinstance(q, int) else (p == q or bool(p & q))
                                        for p, q in zip(x, y))
    diff = sorted(n for n in set(fa) & set(fb) if not same(fa[n], fb[n]))
    build = [n for n in diff if n == "_DllMain@12"]   # holds BUILD_GIT_COMMIT / BUILD_GIT_TREE (build_info.h): reported, not judged
    print(f"functions: {len(fa)} / {len(fb)}  only in A: {len(only_a)}  only in B: {len(only_b)}  different: {len(diff)}")
    for n in only_a[:20]: print("  only A", n)
    for n in only_b[:20]: print("  only B", n)
    for n in diff[:20]: print("  differs", n, "(build strings only if it is DllMain: check)" if n in build else "")
    ok = not (only_a or only_b or [n for n in diff if n not in build])
    print("VERDICT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main() -> int:
    if len(sys.argv) == 6 and sys.argv[1] == "--map":
        # py -3.14 tools/text_identity.py --map A.asi A.map B.asi B.map   (maps: set LINK=/MAP:<file> for the build)
        return main_map(*sys.argv[2:])
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    a, b = sections(sys.argv[1]), sections(sys.argv[2])
    ok = True
    for name in sorted(set(a) | set(b)):
        x, y = a.get(name), b.get(name)
        if x is None or y is None:
            print(f"FAIL {name}: only in {'A' if y is None else 'B'}")
            ok = False
            continue
        if name == ".text":
            same = x == y
            first = next((i for i in range(min(len(x), len(y))) if x[i] != y[i]), min(len(x), len(y)))
            print(f"{'PASS' if same else 'FAIL'} .text  {len(x)} / {len(y)} bytes  sha256 "
                  f"{hashlib.sha256(x).hexdigest()[:16]} / {hashlib.sha256(y).hexdigest()[:16]}"
                  + ("" if same else f"  first diff at +0x{first:X}"))
            ok &= same
        else:
            same = len(x) == len(y)
            print(f"{'PASS' if same else 'FAIL'} {name:6} size {len(x)} / {len(y)}"
                  f"{'  (bytes differ: build strings)' if same and x != y else ''}")
            ok &= same
    print("VERDICT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())

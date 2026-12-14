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


def main() -> int:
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

"""S-handover H3/H4 input: ownership timelines from two copies' "[Own] key K a -> b epoch E host T us" lines.

Usage: py -3.14 tools/own_overlap.py <host log> <guest log>
Prints, per copy, the role changes per key, and the keys whose owner intervals overlap across the copies (both owner at
the same host time), with the overlap length. Exit code = number of overlapping keys.
"""
import re
import sys
from collections import defaultdict

EDGE = re.compile(r"\[Own\] key ([0-9A-F]{16}) (\w+) -> (\w+) epoch (\d+) host (\d+) us")


def timeline(path):
    t = defaultdict(list)   # key -> [(host us, role)]
    for line in open(path, encoding="utf-8", errors="replace"):
        m = EDGE.search(line)
        if m:
            t[m.group(1)].append((int(m.group(5)), m.group(3)))
    return t


def owner_intervals(edges, end):
    out, since = [], None
    for at, role in edges:
        if role == "owner" and since is None:
            since = at
        elif role != "owner" and since is not None:
            out.append((since, at))
            since = None
    if since is not None:
        out.append((since, end))
    return out


def main():
    h, g = timeline(sys.argv[1]), timeline(sys.argv[2])
    end = max([e[-1][0] for e in list(h.values()) + list(g.values()) if e] + [0]) + 1
    keys = sorted(set(h) | set(g))
    # real role changes only: a re-attach logs "replica -> replica" (S-handover run 12: 37 such lines, max 7 edges on a
    # key whose real changes peaked at 4), which is no change of owner
    def real(edges):
        n, prev = 0, "unowned"
        for _, role in edges:
            if role != prev:
                n += 1
            prev = role
        return n
    changes = {k: (real(h.get(k, [])), real(g.get(k, []))) for k in keys}
    print(f"keys {len(keys)}; role changes host {sum(c[0] for c in changes.values())}, guest {sum(c[1] for c in changes.values())}; "
          f"max per key host {max([c[0] for c in changes.values()] + [0])}, guest {max([c[1] for c in changes.values()] + [0])}")
    moved = [k for k in keys if any(r == "owner" for _, r in g.get(k, []))]
    print(f"keys the guest ever owned: {len(moved)}")
    bad = 0
    for k in keys:
        a, b = owner_intervals(h.get(k, []), end), owner_intervals(g.get(k, []), end)
        ov = sum(max(0, min(x1, y1) - max(x0, y0)) for x0, x1 in a for y0, y1 in b)
        if ov > 0:
            bad += 1
            print(f"OVERLAP {k}: {ov / 1000:.1f} ms both owner; host {a}; guest {b}")
    print(f"overlapping keys: {bad}")
    return bad


if __name__ == "__main__":
    sys.exit(main())

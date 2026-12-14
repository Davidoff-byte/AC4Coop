"""Compare two world censuses ([Dev] SdkCensusSec, v2/sdk/examples/census.cpp) taken on two game copies standing at the
same spot, and sort every kind of entity by how it should be synced.

    py -3.14 tools/census_match.py A.tsv B.tsv [--radius 120] [--top 40]
    py -3.14 tools/census_match.py --selftest

Per description (class:components), entities within --radius m of A's player are matched to B's: first by spawn key
(same key class, every axis within one 0.5 m cell: engine/spawnkey Near), else by position within 1 m. Verdict per kind:
  SAME     >= 95 % matched both ways   -> build natively on each copy, bind by key / position (no network spawn)
  DIFFERS  <  50 % matched             -> the copies roll it differently: decline on the replica, replay the owner's
  MIXED    in between                 -> look closer (some placed, some rolled)
  ONE-SIDE present on one copy only    -> streaming range, story state or a copy-local system
Counts are a measurement of these two snapshots, not a proof for the whole game: take several spots.
"""
from __future__ import annotations

import collections
import math
import sys


def load(path: str):
    head, rows = {}, []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("# census"):
                t = line.split()
                head["player"] = tuple(float(v) for v in t[t.index("player") + 1:t.index("player") + 4])
                continue
            if line.startswith("desc\t") or not line.strip():
                continue
            p = line.rstrip("\n").split("\t")
            if len(p) < 7:
                continue
            rows.append({"desc": p[0], "pos": (float(p[1]), float(p[2]), float(p[3])), "key": int(p[4], 16),
                         "kind": int(p[5]), "arch": p[6]})
    return head, rows


def key_near(a: int, b: int, cells: int = 1) -> bool:
    if not a or not b or (a >> 60) != (b >> 60):
        return False
    for sh in (40, 20, 0):
        x, y = (a >> sh) & 0xFFFFF, (b >> sh) & 0xFFFFF
        x = x - (1 << 20) if x & (1 << 19) else x
        y = y - (1 << 20) if y & (1 << 19) else y
        if abs(x - y) > cells:
            return False
    return True


def dist(a, b) -> float:
    return math.dist(a, b)


def match(a_rows, b_rows):
    """For each desc: (count A, count B, matched pairs). Greedy, one-to-one."""
    by_a, by_b = collections.defaultdict(list), collections.defaultdict(list)
    for r in a_rows: by_a[r["desc"]].append(r)
    for r in b_rows: by_b[r["desc"]].append(r)
    out = {}
    for d in set(by_a) | set(by_b):
        xs, ys = by_a.get(d, []), list(by_b.get(d, []))
        used = [False] * len(ys)
        m = 0
        for x in xs:
            best = -1
            for j, y in enumerate(ys):
                if used[j]:
                    continue
                if key_near(x["key"], y["key"]) or dist(x["pos"], y["pos"]) <= 1.0:
                    best = j
                    break
            if best >= 0:
                used[best] = True
                m += 1
        out[d] = (len(xs), len(ys), m)
    return out


def verdict(na: int, nb: int, m: int) -> str:
    if not na or not nb:
        return "ONE-SIDE"
    r = m / max(na, nb)
    return "SAME" if r >= 0.95 else "DIFFERS" if r < 0.5 else "MIXED"


def within(rows, c, radius):
    return [r for r in rows if math.dist(r["pos"][:2], c[:2]) <= radius]


def report(a_path, b_path, radius=120.0, top=40) -> int:
    ha, a = load(a_path)
    hb, b = load(b_path)
    c = ha.get("player", (0, 0, 0))
    gap = dist(ha.get("player", c), hb.get("player", c))
    a, b = within(a, c, radius), within(b, c, radius)
    res = match(a, b)
    tot = collections.Counter()
    print(f"players {gap:.1f} m apart; {len(a)} / {len(b)} entities within {radius:.0f} m of A's player")
    print(f"{'verdict':9} {'A':>5} {'B':>5} {'match':>5}  description")
    for d, (na, nb, m) in sorted(res.items(), key=lambda kv: -max(kv[1][0], kv[1][1]))[:top]:
        print(f"{verdict(na, nb, m):9} {na:5} {nb:5} {m:5}  {d[:90]}")
    for d, (na, nb, m) in res.items():
        tot[verdict(na, nb, m)] += max(na, nb)
    print("entities by verdict:", ", ".join(f"{k} {v}" for k, v in sorted(tot.items())))
    if gap > 5:
        print(f"WARNING: the two players stood {gap:.1f} m apart; the comparison assumes the same spot")
    return 0


def selftest() -> int:
    K = lambda c, x, y, z: ((c + 1) << 60) | ((x & 0xFFFFF) << 40) | ((y & 0xFFFFF) << 20) | (z & 0xFFFFF)
    ok = True
    ok &= key_near(K(0, 10, -3, 5), K(0, 11, -2, 5)) and not key_near(K(0, 10, 0, 0), K(0, 12, 0, 0))
    ok &= not key_near(K(0, 1, 1, 1), K(1, 1, 1, 1)) and not key_near(0, 0)
    a = [{"desc": "Ent:Barrel", "pos": (0, 0, 0), "key": 0}, {"desc": "Ent:Barrel", "pos": (10, 0, 0), "key": 0},
         {"desc": "Ent:NPC", "pos": (5, 5, 0), "key": K(0, 10, 10, 0)}, {"desc": "Ent:Crowd", "pos": (1, 1, 0), "key": 0}]
    b = [{"desc": "Ent:Barrel", "pos": (0.4, 0, 0), "key": 0}, {"desc": "Ent:Barrel", "pos": (10, 0.5, 0), "key": 0},
         {"desc": "Ent:NPC", "pos": (7, 9, 0), "key": K(0, 11, 10, 0)}, {"desc": "Ent:Crowd", "pos": (30, 1, 0), "key": 0},
         {"desc": "Ent:Story", "pos": (2, 2, 0), "key": 0}]
    r = match(a, b)
    ok &= r["Ent:Barrel"] == (2, 2, 2) and verdict(*r["Ent:Barrel"]) == "SAME"
    ok &= r["Ent:NPC"] == (1, 1, 1)                      # far apart, same spawn key: matched by key
    ok &= verdict(*r["Ent:Crowd"]) == "DIFFERS"
    ok &= verdict(*r["Ent:Story"]) == "ONE-SIDE"
    print("SELFTEST:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main() -> int:
    if "--selftest" in sys.argv:
        return selftest()
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 2:
        print(__doc__)
        return 2
    radius = float(sys.argv[sys.argv.index("--radius") + 1]) if "--radius" in sys.argv else 120.0
    top = int(sys.argv[sys.argv.index("--top") + 1]) if "--top" in sys.argv else 40
    return report(args[0], args[1], radius, top)


if __name__ == "__main__":
    sys.exit(main())

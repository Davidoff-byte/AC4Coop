"""Crew-on-deck judge (docs/v2/design/parity.md K1 / K2; pre-registered 2026-12-10 before its first run).

Input: two phase1 logs with [Log] Deck=1 (sync/owned DeckCensus):
  "[Deck] <NetId> owner|replica on <kind> <id> local x y z host <us> us"
  "[Deck] <NetId> replica off want <kind> <id> at x y z host <us> us"
Pairs every replica line with the owner line of the same NetId (from the other log) whose host time is nearest to
replica time - delay (GuardDelayMs, default 150 ms), within 0.6 s. Only pairs where the owner stands on a ship count.
  K1 on deck: the replica stands on the same ship (same kind and id) on >= 99.5 % of pairs
  K2 ship-local: |replica local - owner local| p95 <= 0.5 m over the K1 pairs
  N  pairs >= 30 (else INVALID: too few crew samples)
Usage: deck_judge.py <log a> <log b> [delayMs]
Last line: "DECK N=<n> K1=<frac> K2p95=<m> VERDICT=<PASS|FAIL|INVALID>".
"""
import bisect
import math
import re
import sys

ON = re.compile(r"\[Deck\] ([0-9A-F]{8}) (owner|replica) on (\d+) ([0-9A-F]{8}) local (\S+) (\S+) (\S+) host (\d+) us")
OFF = re.compile(r"\[Deck\] ([0-9A-F]{8}) replica off want (\d+) ([0-9A-F]{8}) at \S+ \S+ \S+ host (\d+) us")


def read(path, owners, replicas):
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = ON.search(line)
            if m:
                nid, role, kind, sid = m.group(1), m.group(2), int(m.group(3)), m.group(4)
                loc = (float(m.group(5)), float(m.group(6)), float(m.group(7)))
                t = int(m.group(8))
                if role == "owner":
                    owners.setdefault(nid, []).append((t, kind, sid, loc))
                else:
                    replicas.append((nid, t, kind, sid, loc))
                continue
            m = OFF.search(line)
            if m:
                replicas.append((m.group(1), int(m.group(4)), None, None, None))


def main():
    a, b = sys.argv[1], sys.argv[2]
    delay = int(sys.argv[3]) * 1000 if len(sys.argv) > 3 else 150000
    owners, replicas = {}, []
    read(a, owners, replicas)
    read(b, owners, replicas)
    for v in owners.values():
        v.sort()
    n = on = 0
    errs = []
    for nid, t, kind, sid, loc in replicas:
        lst = owners.get(nid)
        if not lst:
            continue
        times = [x[0] for x in lst]
        want = t - delay
        i = bisect.bisect_left(times, want)
        best = None
        for j in (i - 1, i):
            if 0 <= j < len(lst) and abs(lst[j][0] - want) <= 600000:
                if best is None or abs(lst[j][0] - want) < abs(best[0] - want):
                    best = lst[j]
        if best is None:
            continue
        n += 1
        if kind is not None and kind == best[1] and sid == best[2]:
            on += 1
            errs.append(math.dist(loc, best[3]))
    errs.sort()
    p95 = errs[min(len(errs) - 1, int(0.95 * len(errs)))] if errs else float("nan")
    k1 = on / n if n else 0.0
    print(f"pairs {n}, on the same ship {on}, ship-local error p50 {errs[len(errs)//2] if errs else float('nan'):.3f} m p95 {p95:.3f} m max {errs[-1] if errs else float('nan'):.3f} m")
    if n < 30:
        v = "INVALID"
    else:
        v = "PASS" if (k1 >= 0.995 and p95 <= 0.5) else "FAIL"
    print(f"DECK N={n} K1={k1:.4f} K2p95={p95:.3f} VERDICT={v}")


if __name__ == "__main__":
    main()

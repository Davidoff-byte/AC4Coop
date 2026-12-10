"""Crew-on-deck judge (docs/v2/design/parity.md K1 / K2; pre-registered 2026-12-10 before its first run).

Input: two phase1 logs with [Log] Deck=1 (sync/owned DeckCensus):
  "[Deck] <NetId> owner|replica on <kind> <id> local x y z host <us> us"
  "[Deck] <NetId> replica off want <kind> <id> at x y z host <us> us"
Pairs every replica line with the owner line of the same NetId (from the other log) whose host time is nearest to
replica time - delay (GuardDelayMs, default 150 ms), within 0.6 s. Only pairs where the owner stands on a ship count.
  K1 on deck: the replica stands on the same ship (same kind and id) on >= 99.5 % of pairs
  K2 ship-local: |replica local - owner local| p95 <= 0.5 m over the K1 pairs
  N  pairs >= 30 (else INVALID: too few crew samples)
v2 (registered 2026-12-10 after run 1 of arm 1, before run 2; run 1 stays FAIL under v1):
  - the census is 5 Hz (was 1 Hz: the nearest owner sample could be 0.5 s off, ~1.2 m for walking crew); the owner's
    ship-local pose is interpolated between the two samples around replica time - delay (same ship, <= 0.5 s apart),
    else the nearest within 0.25 s.
  - "replica held" lines (CrewDeck hides a replica whose ship is not on this copy yet, e.g. the ~15 s ghost settle after
    a world reload) are counted as H and left out of K1 / K2: there is nothing to stand on and the body is hidden. H is
    reported; the missing ship itself is a ship-presence defect (parity S1), not a crew one.
v3 (registered 2026-12-11 after run 4, before run 5; runs 1-4 keep their verdicts):
  - a body known dead ("[Own] death of <NetId> known here ... host <us> us", either copy) is a corpse, not crew, from
    its death until a new life of that NetId ("key <NetId> unowned -> ..."): its samples are counted as D and left out
    of K1 / K2. Corpse placement is its own parity item (parity C1), judged elsewhere.
Usage: deck_judge.py <log a> <log b> [delayMs]
Last line: "DECK N=<n> K1=<frac> K2p95=<m> VERDICT=<PASS|FAIL|INVALID>".
"""
import bisect
import math
import re
import sys

ON = re.compile(r"\[Deck\] ([0-9A-F]{8}) (owner|replica) on (\d+) ([0-9A-F]{8}) local (\S+) (\S+) (\S+) host (\d+) us")
HELD = re.compile(r"\[Deck\] ([0-9A-F]{8}) replica held want")
OFF = re.compile(r"\[Deck\] ([0-9A-F]{8}) replica off want (\d+) ([0-9A-F]{8}) at \S+ \S+ \S+ host (\d+) us")


HELD_N = [0]
DEATH = re.compile(r"\[Own\] death of ([0-9A-F]{8}) known here: .* host (\d+) us")
LIFE = re.compile(r"\[Own\] key 00000000([0-9A-F]{8}) unowned -> \S+ epoch \d+ host (\d+) us")
EDGES = {}   # NetId -> sorted [(host us, 'd' death | 'l' new life)]


def read(path, owners, replicas):
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = DEATH.search(line) or LIFE.search(line)
            if m:
                EDGES.setdefault(m.group(1), []).append((int(m.group(2)), "d" if "death of" in line else "l"))
                continue
            if HELD.search(line):
                HELD_N[0] += 1
                continue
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
    for v in EDGES.values():
        v.sort()

    def dead(nid, t):
        st = False
        for ts, k in EDGES.get(nid, ()):
            if ts > t:
                break
            st = (k == "d")
        return st
    n = on = dn = 0
    errs = []
    for nid, t, kind, sid, loc in replicas:
        if dead(nid, t - delay) or dead(nid, t):
            dn += 1
            continue
        lst = owners.get(nid)
        if not lst:
            continue
        times = [x[0] for x in lst]
        want = t - delay
        i = bisect.bisect_left(times, want)
        best = None
        if 0 < i < len(lst):
            a0, b0 = lst[i - 1], lst[i]
            if a0[1] == b0[1] and a0[2] == b0[2] and b0[0] - a0[0] <= 500000:
                f = (want - a0[0]) / (b0[0] - a0[0]) if b0[0] > a0[0] else 0.0
                best = (want, a0[1], a0[2], tuple(a0[3][k] + f * (b0[3][k] - a0[3][k]) for k in range(3)))
        if best is None:
            for j in (i - 1, i):
                if 0 <= j < len(lst) and abs(lst[j][0] - want) <= 250000:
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
    print(f"held (ship not here, hidden): {HELD_N[0]} samples")
    print(f"dead (corpse, not crew): {dn} samples")
    print(f"DECK N={n} K1={k1:.4f} K2p95={p95:.3f} H={HELD_N[0]} D={dn} VERDICT={v}")


if __name__ == "__main__":
    main()

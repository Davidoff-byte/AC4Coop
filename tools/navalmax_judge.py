"""S-naval max add-on judge ([Coop] NavalMaxMirror; checks pre-registered 2026-12-06 in tools/scenarios/S-naval.ps1).
   py -3.14 tools/navalmax_judge.py <host log> <guest log> <hostS> <hostE> <guestS> <guestE>
Over phase S (log line ranges as naval_judge.py), pairing every guest bound track line of a ship with the host's track line
of it nearest in host time (within 1.5 s), from 2 s after that ship's first guest line:
  M1  max: the guest's max equals the host's within 0.01 on >= 99 % of >= 20 pairs
  M2  ratio: guest hull/max within 0.01 of host hull/max on >= 98 % of the pairs whose host hull did not change within 1 s
  M3  cripple: every host cripple (crippled 0 -> 1) of a bound ship shows on the guest within 1500 ms, and no guest cripple
      lacks a host cripple of that ship within +-1500 ms (reported n/a when no cripple happened in S)
Prints the counts and a JUDGE line."""
import re, sys, bisect
US = r'host (\d+) us'
TRACK = re.compile(r'\[Ship\] track ([0-9A-F]{8}) (host|bound) pos \S+ \S+ \S+ dist \d+ ' + US + r' hull ([-\d.]+)/([-\d.]+) crip (-?\d+)')
HCRIP = re.compile(r'\[Naval\] host ship ([0-9A-F]{8}) crippled 0 -> 1 .*?' + US)
GCRIP = re.compile(r'\[Naval\] bound ship ([0-9A-F]{8}) crippled 0 -> 1 .*?' + US)

def lines(p, s, e):
    with open(p, encoding='utf-8', errors='replace') as f:
        return [l for i, l in enumerate(f, 1) if int(s) <= i <= int(e)]

def main():
    hp, gp, hs, he, gs, ge = sys.argv[1:7]
    H, G = lines(hp, hs, he), lines(gp, gs, ge)
    ht = {}
    for l in H:
        m = TRACK.search(l)
        if m and m.group(2) == 'host': ht.setdefault(m.group(1), []).append((int(m.group(3)), float(m.group(4)), float(m.group(5))))
    for v in ht.values(): v.sort()
    first = {}; pairs = []
    for l in G:
        m = TRACK.search(l)
        if not m or m.group(2) != 'bound' or m.group(1) not in ht: continue
        sid, t, gh, gm = m.group(1), int(m.group(3)), float(m.group(4)), float(m.group(5))
        first.setdefault(sid, t)
        if t - first[sid] < 2_000_000: continue
        arr = ht[sid]; ts = [a[0] for a in arr]; i = bisect.bisect_left(ts, t)
        best = min((arr[j] for j in (i - 1, i) if 0 <= j < len(arr)), key=lambda a: abs(a[0] - t), default=None)
        if not best or abs(best[0] - t) > 1_500_000: continue
        steady = all(abs(a[1] - best[1]) < 1e-3 for a in arr if abs(a[0] - best[0]) <= 1_000_000)
        pairs.append((sid, gh, gm, best[1], best[2], steady))
    n = len(pairs)
    m1 = sum(1 for p in pairs if abs(p[2] - p[4]) <= 0.01)
    st = [p for p in pairs if p[5] and p[2] > 0 and p[4] > 0]
    m2 = sum(1 for p in st if abs(p[1] / p[2] - p[3] / p[4]) <= 0.01)
    hc = [(m.group(1), int(m.group(2))) for l in H for m in [HCRIP.search(l)] if m]
    gc = [(m.group(1), int(m.group(2))) for l in G for m in [GCRIP.search(l)] if m]
    shown = sum(1 for s, t in hc if any(gs_ == s and 0 <= gt - t <= 1_500_000 for gs_, gt in gc))
    orphan = sum(1 for s, t in gc if not any(hs_ == s and abs(t - ht_) <= 1_500_000 for hs_, ht_ in hc))
    M1 = n >= 20 and m1 >= 0.99 * n
    M2 = len(st) >= 20 and m2 >= 0.98 * len(st)
    M3 = 'n/a' if not hc and not gc else (shown == len(hc) and orphan == 0)
    worst = sorted(pairs, key=lambda p: -abs(p[2] - p[4]))[:3]
    print(f'M1 max equal {m1}/{n}; worst {[(p[0], p[2], p[4]) for p in worst]}')
    print(f'M2 ratio within 0.01 {m2}/{len(st)}')
    print(f'M3 host cripples {len(hc)} shown on guest {shown}; guest cripples without host {orphan}')
    print(f'JUDGE M1={M1} M2={M2} M3={M3}')

if __name__ == '__main__':
    main()

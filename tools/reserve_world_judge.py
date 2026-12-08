"""[Coop] ShipReserveWorld judge (docs/v2/evidence/polish-2026-12-07.md "S-reserve", pre-registered RW1-RW3).
Per copy log (host and guest, both run with Coop.ShipReserveWorld=1 and Dev.JackdawReserveOnly=1):
RW1 (the rule): every '[Spawn] world gen N: world W naval manager M (of n), reserve R owner O kept K' line with R != 0
     has K == 1 exactly when M != 0 and O == M + 8.
RW2 (the World outlives a player swap): at least one such line, on either copy, with R != 0 and K == 1 whose gen is
     above the gen of that reserve's '[Spawn] jackdaw reserve spec R cloned ... world gen G' line.
RW3 (the reserve builds a ghost): every '[Spawn] jackdaw from the reserve spec' line is followed on the same copy by
     '[PeerShip] ghost of peer N built' within 30 s, and there is at least one, on a copy, after a line counted in RW2.
Amendment 1 (after run 1, before run 2; run 1 stays FAIL): the line now ends 'listed L usable U' (run 1: 'kept K', still
read). RW1: usable == 1 exactly when O == M + 8, and listed == 1 whenever usable == 1. RW2: a reserve with a line where it
is listed and not usable (another World current: the travel's loading World) and a later line where the same reserve is
usable (it outlived the travel). RW3's "after" is after that later line.
Last line: 'RESERVE RW1= RW2= RW3= lines=N kept=K builds=B VERDICT=<PASS|FAIL>'  (C, F, R come from S-sea-aboard's output)
usage: py -3.14 tools/reserve_world_judge.py <host phase1_log> <guest phase1_log>
"""
import re
import sys

GEN = re.compile(r'^\s*([\d.]+)\s+\d+\s+\w\s+\[Spawn\] world gen (\d+): world ([0-9A-F]{8}) naval manager ([0-9A-F]{8}) \(of (\d+)\), '
                 r'reserve ([0-9A-F]{8}) owner ([0-9A-F]{8}) (?:kept (\d)|listed (\d) usable (\d))')
CLONE = re.compile(r'^\s*([\d.]+)\s+\d+\s+\w\s+\[Spawn\] jackdaw reserve spec ([0-9A-F]{8}) cloned from [0-9A-F]{8} \(class \d+, world gen (\d+)\)')
FROM = re.compile(r'^\s*([\d.]+)\s+\d+\s+\w\s+\[Spawn\] jackdaw from the reserve spec ([0-9A-F]{8})')
BUILT = re.compile(r'^\s*([\d.]+)\s+\d+\s+\w\s+\[PeerShip\] ghost of peer \d+ built')


def judge(name, path):
    gens, clones, froms, builts = [], {}, [], []
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            m = GEN.match(line)
            if m:
                old = m.group(8) is not None
                gens.append((float(m.group(1)), int(m.group(2)), int(m.group(3), 16), int(m.group(4), 16), int(m.group(6), 16),
                             int(m.group(7), 16), int(m.group(8) if old else m.group(10)), None if old else int(m.group(9))))
                continue
            m = CLONE.match(line)
            if m:
                clones[int(m.group(2), 16)] = int(m.group(3))
                continue
            m = FROM.match(line)
            if m:
                froms.append(float(m.group(1)))
                continue
            m = BUILT.match(line)
            if m:
                builts.append(float(m.group(1)))
    rw1, kept_after, away = True, [], set()
    for t, gen, w, mgr, res, own, kept, listed in gens:
        if not res:
            print(f'{name} {t:.3f} gen {gen}: world {w:08X} manager {mgr:08X}, no reserve')
            continue
        want = 1 if (mgr and own == mgr + 8) else 0
        ok = kept == want and (listed is None or not kept or listed == 1)
        rw1 = rw1 and ok
        if listed is None:   # run 1's rule: kept above the clone's gen
            if kept and res in clones and gen > clones[res]:
                kept_after.append(t)
        else:
            if listed and not kept:
                away.add(res)
            elif kept and res in away:
                kept_after.append(t)
        print(f'{name} {t:.3f} gen {gen}: world {w:08X} manager {mgr:08X} reserve {res:08X} (cloned gen {clones.get(res, "?")}) '
              f'owner {own:08X} {"kept" if listed is None else "listed %d usable" % listed} {kept} (rule {want}) -> {ok}')
    rw3_all = True
    for t in froms:
        ok = any(t <= b <= t + 30.0 for b in builts)
        rw3_all = rw3_all and ok
        print(f'{name} {t:.3f} jackdaw from the reserve -> ghost built within 30 s {ok}')
    after = [t for t in froms if kept_after and t > min(kept_after)]
    return rw1, kept_after, rw3_all, after, len(gens), len(froms)


def main():
    h = judge('host', sys.argv[1])
    g = judge('guest', sys.argv[2])
    rw1 = h[0] and g[0]
    rw2 = bool(h[1] or g[1])
    rw3 = h[2] and g[2] and bool(h[3] or g[3])
    verdict = 'PASS' if (rw1 and rw2 and rw3) else 'FAIL'
    print(f'RESERVE RW1={rw1} RW2={rw2} RW3={rw3} lines={h[4] + g[4]} kept={len(h[1]) + len(g[1])} builds={h[5] + g[5]} VERDICT={verdict}')


if __name__ == '__main__':
    main()

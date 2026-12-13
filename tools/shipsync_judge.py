"""S-shipsync judge ([Coop] ShipLook / ShipDamage / ShipCripple / ShipReentry; pre-registered 2026-12-13 in
docs/v2/design/ship-sync.md "Test plan", before any run).
   py -3.14 tools/shipsync_judge.py <host log> <guest log> [hostS hostE guestS guestE]
Optional 1-based line ranges limit each log to phase S (as naval_judge.py). Checks:
  L1 look (S3 of parity.md): every guest '[ShipLook] pair' line with a known local look has eq 1; >= 5 such pairs;
     unknown local looks <= 10 % of all pair lines
  D1 damage: every host '[ShipDamage] host X stages changed' at host time t has a guest '[ShipDamage] bound X: wrote'
     line in [t, t + 2 s] and no guest 'bound X: layout differs' line in that window; >= 3 host changes (else n/a)
  C1 cripple: every host 'crippled 0 -> 1' of a ship shows on the guest ('bound ship X crippled 0 -> 1') within 1.5 s
     (n/a with no host cripple)
  R1 reentry: >= 1 guest '[Ship] park X' followed by '[Ship] reentry X'; for each, no '[Ship] bind X' and no
     '[Spawn] ship fire tag X' between the park and the reentry (the same hull came back, no second one)
  R2 extras: the guest's '[Stats] ships ... guestOnly1k=N' is 0 on >= 95 % of its stats lines
  C  no crash context file is judged here (the rig's own C check stays)
Prints counts and a JUDGE line. A check with no data prints n/a and is not a PASS."""
import re, sys
US = r'host (\d+) us'
PAIR = re.compile(r'\[ShipLook\] pair ([0-9A-F]{8}) .*\| local (known|unknown) .*\| eq (\d)')
HDMG = re.compile(r'\[ShipDamage\] host ([0-9A-F]{8}) stages changed.*?' + US)
GDMG = re.compile(r'\[ShipDamage\] bound ([0-9A-F]{8}): (wrote|layout differs|unreadable|differ) (-?\d+).*?' + US)
HCRIP = re.compile(r'\[Naval\] host ship ([0-9A-F]{8}) crippled 0 -> 1 .*?' + US)
GCRIP = re.compile(r'\[Naval\] bound ship ([0-9A-F]{8}) crippled 0 -> 1 .*?' + US)
PARK = re.compile(r'\[Ship\] park ([0-9A-F]{8}): hull')
BACK = re.compile(r'\[Ship\] reentry ([0-9A-F]{8}): hull')
OVER = re.compile(r'\[Ship\] park ([0-9A-F]{8}) over')
BIND = re.compile(r'\[Ship\] bind ([0-9A-F]{8}) ')
FIRE = re.compile(r'\[Spawn\] ship fire tag ([0-9A-F]{8}) ')
GONLY = re.compile(r'\[Stats\] ships guest .*guestOnly1k=(\d+)')


def lines(p, s=None, e=None):
    with open(p, encoding='utf-8', errors='replace') as f:
        return [l for i, l in enumerate(f, 1) if s is None or int(s) <= i <= int(e)]


def main():
    a = sys.argv[1:]
    if len(a) not in (2, 6):
        print(__doc__); sys.exit(2)
    H = lines(a[0], *(a[2:4] if len(a) == 6 else ()))
    G = lines(a[1], *(a[4:6] if len(a) == 6 else ()))

    pairs = [m.groups() for l in G for m in [PAIR.search(l)] if m]
    known = [p for p in pairs if p[1] == 'known']
    eq = sum(1 for p in known if p[2] == '1')
    unk = len(pairs) - len(known)
    L1 = 'n/a' if not pairs else (len(known) >= 5 and eq == len(known) and unk <= 0.10 * len(pairs))
    print(f'L1 look pairs {len(pairs)} known {len(known)} eq {eq} unknown {unk}; '
          f'not equal {[p[0] for p in known if p[2] != "1"][:8]}')

    hc = [(m.group(1), int(m.group(2))) for l in H for m in [HDMG.search(l)] if m]
    gd = [(m.group(1), m.group(2), int(m.group(3)), int(m.group(4))) for l in G for m in [GDMG.search(l)] if m]
    shown = bad = 0
    for sid, t in hc:
        win = [g for g in gd if g[0] == sid and 0 <= g[3] - t <= 2_000_000]
        if any(g[1] == 'wrote' for g in win): shown += 1
        if any(g[1] == 'layout differs' for g in win): bad += 1
    D1 = 'n/a' if len(hc) < 3 else (shown == len(hc) and bad == 0)
    print(f'D1 host stage changes {len(hc)} written on guest within 2 s {shown}; layout mismatches {bad}; '
          f'guest layout-differs lines {sum(1 for g in gd if g[1] == "layout differs")}')

    hk = [(m.group(1), int(m.group(2))) for l in H for m in [HCRIP.search(l)] if m]
    gk = [(m.group(1), int(m.group(2))) for l in G for m in [GCRIP.search(l)] if m]
    cs = sum(1 for s, t in hk if any(g == s and 0 <= gt - t <= 1_500_000 for g, gt in gk))
    C1 = 'n/a' if not hk else cs == len(hk)
    print(f'C1 host cripples {len(hk)} shown on guest within 1.5 s {cs}')

    open_ = {}; cycles = 0; dup = 0; expired = 0
    for l in G:
        m = PARK.search(l)
        if m: open_[m.group(1)] = []; continue
        m = OVER.search(l)
        if m: open_.pop(m.group(1), None); expired += 1; continue
        m = BACK.search(l)
        if m and m.group(1) in open_:
            ev = open_.pop(m.group(1)); cycles += 1
            if ev: dup += 1
            continue
        for rx in (BIND, FIRE):
            m = rx.search(l)
            if m and m.group(1) in open_: open_[m.group(1)].append(l.strip()[:120])
    R1 = 'n/a' if not cycles else dup == 0
    print(f'R1 park -> reentry cycles {cycles} with a second bind/build {dup}; parks expired {expired}')

    go = [int(m.group(1)) for l in G for m in [GONLY.search(l)] if m]
    R2 = 'n/a' if not go else sum(1 for x in go if x == 0) >= 0.95 * len(go)
    print(f'R2 guest stats lines {len(go)} with guestOnly1k 0: {sum(1 for x in go if x == 0)}')

    print(f'JUDGE L1={L1} D1={D1} C1={C1} R1={R1} R2={R2}')


if __name__ == '__main__':
    main()

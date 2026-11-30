"""S-naval judge (tools/scenarios/S-naval.ps1): phase S of a host and a guest log.
   py -3.14 tools/naval_judge.py <host log> <guest log> <hostS> <hostE> <guestS> <guestE>
Prints N1..N5 (and the reported real-fire counts) and a JUDGE line. Checks as pre-registered in the scenario header."""
import re
import sys

US = r'host (\d+) us'
TEST = re.compile(r'\[Naval\] test hit sent to the host: peer \d+ ship ([0-9A-F]{8}) .*? volley ([0-9A-F]{8}) ok (\d) ' + US)
APPLIED = re.compile(r'\[Naval\] hit applied on host ship ([0-9A-F]{8}) from peer \d+: volley ([0-9A-F]{8}) damage [-\d.]+ ok (\d) .*? hull ([-\d.]+)/([-\d.]+) crip (-?\d+) ' + US)
AITEST = re.compile(r'\[Naval\] ai test hit sent: peer \d+ ship ([0-9A-F]{8}) .*? volley ([0-9A-F]{8}) ok (\d) ' + US)
AIAPPLIED = re.compile(r'\[Naval\] ai hit applied from ([0-9A-F]{8}) from peer \d+: volley ([0-9A-F]{8}) damage [-\d.]+ ok (\d) .*? hull ([-\d.]+)/([-\d.]+) crip (-?\d+) ' + US)
TRACK = re.compile(r'\[Ship\] track ([0-9A-F]{8}) (host|bound) pos \S+ \S+ \S+ dist \d+ ' + US + r' hull ([-\d.]+)/([-\d.]+) crip (-?\d+)')
SELF = re.compile(r'\[PeerShip\] track self pos \S+ \S+ \S+ ' + US + r' hull ([-\d.]+)')
HCRIP = re.compile(r'\[Naval\] host ship ([0-9A-F]{8}) crippled 0 -> 1 .*?' + US)
HSINK = re.compile(r'\[Naval\] host ship ([0-9A-F]{8}) hull [-\d.]+ -> [-\d.]+ \(sinking\) ' + US)
GCRIP = re.compile(r'\[Naval\] bound ship ([0-9A-F]{8}) crippled 0 -> 1 .*?' + US)
GMIRROR = re.compile(r'\[Naval\] mirror ([0-9A-F]{8}) hull [-\d.]+ -> ([-\d.]+) .*? ok 1 ' + US)
STATS = re.compile(r'\[Stats\] naval (host|guest) replicaEvents=(\d+) replicaOther=(\d+) toHost=(\d+) aiOnGhost=(\d+) ownDropped=(\d+) dropped=(\d+)')
REAL = re.compile(r'\[Naval\] (hit relayed to the host|ai hit relayed to the ghost\'s owner)')


def window(path, a, b):
    with open(path, encoding='utf-8', errors='replace') as f:
        return f.read().splitlines()[a:b]


def grab(rx, lines):
    return [m for l in lines for m in [rx.search(l)] if m]


def main():
    hp, gp, hs, he, gs, ge = sys.argv[1:7]
    hl, gl = window(hp, int(hs), int(he)), window(gp, int(gs), int(ge))
    res = {}
    # N1 relay: guest test hits applied on the host within 2 s
    sent = [(m.group(1), m.group(2), int(m.group(4))) for m in grab(TEST, gl) if m.group(3) == '1']
    app = {m.group(2): (m.group(1), m.group(3) == '1', float(m.group(4)), int(m.group(7))) for m in grab(APPLIED, hl)}
    ok1 = sum(1 for s, v, t in sent if v in app and app[v][1] and 0 <= app[v][3] - t <= 2000000)
    res['N1'] = len(sent) >= 5 and ok1 >= 0.9 * len(sent)
    print(f'N1 relay: {ok1} of {len(sent)} guest test hits applied on the host within 2 s (bar >= 90 %, >= 5 sent)')
    # N2 damage: the host ship's hull drops within 3 s after an applied hit
    htrack = {}
    for m in grab(TRACK, hl):
        htrack.setdefault(m.group(1), []).append((int(m.group(3)), float(m.group(4)), float(m.group(5)), int(m.group(6))))
    drops = checked = 0
    for v, (s, ok, before, t) in app.items():
        if not ok or before < 0:
            continue
        after = [h for tt, h, mx, c in htrack.get(s, []) if t < tt <= t + 3000000]
        if after:
            checked += 1
            if min(after) < before - 1e-3:
                drops += 1
    res['N2'] = checked >= 5 and drops >= 0.5 * checked
    print(f'N2 damage: the host ship\'s hull dropped within 3 s after {drops} of {checked} applied hits with a track line (bar >= 50 %, >= 5)')
    # N3 mirror: a damaged host ship's hull on the guest's bound hull within 1 % of max, within [t, t + 1.5 s]
    gtrack = {}
    for m in grab(TRACK, gl):
        gtrack.setdefault(m.group(1), []).append((int(m.group(3)), float(m.group(4))))
    pairs = within = 0
    for s, rows in htrack.items():
        g = gtrack.get(s)
        if not g:
            continue
        for t, h, mx, c in rows:
            if mx <= 0 or h >= mx - 1e-3:
                continue
            cand = [gh for gt, gh in g if t <= gt <= t + 1500000]
            if not cand:
                continue
            pairs += 1
            if any(abs(gh - h) <= 0.01 * mx for gh in cand):
                within += 1
    res['N3'] = pairs >= 20 and within >= 0.9 * pairs
    print(f'N3 mirror: the guest\'s bound hull within 1 % of max of the host\'s damaged hull within 1.5 s on {within} of {pairs} host track lines (bar >= 90 %, >= 20)')
    # N4 state: every host cripple / sink of a ship in S shows on the guest within 2 s; at least one
    events = [('cripple', m.group(1), int(m.group(2))) for m in grab(HCRIP, hl)] + [('sink', m.group(1), int(m.group(2))) for m in grab(HSINK, hl)]
    gc = [(m.group(1), int(m.group(2))) for m in grab(GCRIP, gl)]
    gm = [(m.group(1), float(m.group(2)), int(m.group(3))) for m in grab(GMIRROR, gl)]
    matched = 0
    for kind, s, t in events:
        if kind == 'cripple':
            hit = any(x == s and 0 <= tt - t <= 2000000 for x, tt in gc)
        else:
            hit = any(x == s and h <= 0.0 and 0 <= tt - t <= 2000000 for x, h, tt in gm)
        matched += 1 if hit else 0
        print(f'  N4 {kind} {s} at host {t}: on the guest within 2 s {hit}')
    res['N4'] = len(events) >= 1 and matched == len(events)
    print(f'N4 state: {matched} of {len(events)} host cripple/sink events shown on the guest within 2 s (bar all, >= 1)')
    # N5 AI -> guest: the host's AI test hits applied on the guest within 2 s; the guest's own hull drops within 3 s
    aisent = [(m.group(2), int(m.group(4))) for m in grab(AITEST, hl) if m.group(3) == '1']
    aiapp = {m.group(2): (m.group(3) == '1', float(m.group(4)), int(m.group(7))) for m in grab(AIAPPLIED, gl)}
    ok5 = sum(1 for v, t in aisent if v in aiapp and aiapp[v][0] and 0 <= aiapp[v][2] - t <= 2000000)
    selft = sorted((int(m.group(1)), float(m.group(2))) for m in grab(SELF, gl))
    d5 = c5 = 0
    for v, (ok, before, t) in aiapp.items():
        if not ok or before < 0:
            continue
        after = [h for tt, h in selft if t < tt <= t + 3000000]
        if after:
            c5 += 1
            if min(after) < before - 1e-3:
                d5 += 1
    res['N5'] = len(aisent) >= 5 and ok5 >= 0.9 * len(aisent) and c5 >= 5 and d5 >= 0.5 * c5
    print(f'N5 ai -> guest: {ok5} of {len(aisent)} host ai test hits applied on the guest within 2 s (bar >= 90 %, >= 5); '
          f'the guest\'s hull dropped within 3 s after {d5} of {c5} (bar >= 50 %, >= 5)')
    for name, ls in (('host', hl), ('guest', gl)):
        st = grab(STATS, ls)
        if len(st) >= 2:
            a, b = st[0], st[-1]
            d = [int(b.group(k)) - int(a.group(k)) for k in range(2, 8)]
            print(f'reported {name}: replica events {d[0]} (other attackers {d[1]}), our hits to the host {d[2]}, ai hits on a ghost {d[3]}, '
                  f'own hits dropped {d[4]}, ring drops {d[5]}; real relays sent {sum(1 for l in ls if REAL.search(l))}')
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in res.items()))


if __name__ == '__main__':
    main()

"""S-sea-pvp judge (tools/scenarios/S-sea-pvp.ps1): phase S of a host and a guest log.
   py -3.14 tools/pvp_judge.py <host log> <guest log> <hostS> <hostE> <guestS> <guestE> <delayMs>
Prints PV1..PV3 (and the reported real-fire counts) and a JUDGE line. Checks as pre-registered in the scenario header."""
import re
import sys

SENT = re.compile(r'\[Pvp\] test hit sent to peer (\d+): .*? volley ([0-9A-F]{8}) .*? ok (\d) host (\d+) us')
APPLIED = re.compile(r'\[Pvp\] hit applied from peer (\d+): ammo \d+ volley ([0-9A-F]{8}) ok (\d) .*? hull ([-\d.]+) host (\d+) us')
SELF = re.compile(r'\[PeerShip\] track self pos [-\d.]+ [-\d.]+ [-\d.]+ host (\d+) us hull ([-\d.]+)')
GHOST = re.compile(r'\[PeerShip\] track ghost \d+ pos [-\d.]+ [-\d.]+ [-\d.]+ host (\d+) us dist [-\d.]+ hull ([-\d.]+)')
STATS = re.compile(r'\[Stats\] pvp ghostEvents=(\d+) captured=(\d+) dropped=(\d+) tx=(\d+) txFail=(\d+) rx=(\d+) applied=(\d+) applyFail=(\d+) test=(\d+)')
REAL = re.compile(r'\[Pvp\] hit sent to peer')


def window(path, a, b):
    with open(path, encoding='utf-8', errors='replace') as f:
        return f.read().splitlines()[a:b]


def at(track, t):
    for i in range(1, len(track)):
        if track[i - 1][0] <= t <= track[i][0]:
            t0, t1 = track[i - 1][0], track[i][0]
            f = 0.0 if t1 == t0 else (t - t0) / (t1 - t0)
            return track[i - 1][1] + (track[i][1] - track[i - 1][1]) * f
    return None


def main():
    hp, gp, hs, he, gs, ge, delay = sys.argv[1:8]
    hl, gl = window(hp, int(hs), int(he)), window(gp, int(gs), int(ge))
    res = {}
    sent = [(int(m.group(4)), m.group(2)) for l in hl for m in [SENT.search(l)] if m and m.group(3) == '1']
    applied = {m.group(2): (int(m.group(5)), m.group(3) == '1', float(m.group(4))) for l in gl for m in [APPLIED.search(l)] if m}
    hits = sum(1 for t, v in sent if v in applied and applied[v][1] and 0 <= applied[v][0] - t <= 2000000)
    res['PV1'] = len(sent) >= 5 and hits >= 0.9 * len(sent)
    print(f'PV1 relay: {hits} of {len(sent)} test hits sent by the host were applied on the guest within 2 s (bar >= 90 %, >= 5 sent)')
    selft = sorted((int(m.group(1)), float(m.group(2))) for l in gl for m in [SELF.search(l)] if m)
    drops, checked = 0, 0
    for v, (ta, ok, hb) in applied.items():
        if not ok:
            continue
        after = [h for t, h in selft if ta < t <= ta + 3000000]
        if after and hb >= 0:
            checked += 1
            if min(after) < hb - 1e-3:
                drops += 1
    first, last = (selft[0][1], selft[-1][1]) if selft else (-1.0, -1.0)
    res['PV2'] = checked >= 5 and drops >= 0.5 * checked and last < first
    print(f'PV2 damage: the guest\'s own hull dropped within 3 s after {drops} of {checked} applied hits (bar >= 50 %); '
          f'hull {first:.1f} -> {last:.1f} over S')
    ghost = sorted((int(m.group(1)), float(m.group(2))) for l in hl for m in [GHOST.search(l)] if m)
    mx = 0.0
    for l in gl:
        m = re.search(r'\| hull self [-\d.]+/([-\d.]+)', l)
        if m:
            mx = max(mx, float(m.group(1)))
    errs = []
    for t, hg in ghost:
        hs_ = at(selft, t - int(delay) * 1000)
        if hs_ is not None and hg >= 0 and hs_ >= 0:
            errs.append(abs(hg - hs_))
    tol = 0.01 * mx if mx > 0 else 1.0
    within = sum(1 for e in errs if e <= tol)
    res['PV3'] = len(errs) >= 20 and within >= 0.9 * len(errs)
    print(f'PV3 mirror: the host\'s ghost hull within 1 % of max ({tol:.1f}) of the guest\'s own hull at t - {delay} ms on {within} of {len(errs)} pairs (bar >= 90 %, >= 20)')
    for name, ls in (('host', hl), ('guest', gl)):
        st = [m for l in ls for m in [STATS.search(l)] if m]
        if len(st) >= 2:
            a, b = st[0], st[-1]
            d = [int(b.group(k)) - int(a.group(k)) for k in range(1, 10)]
            print(f'reported {name}: ghost-target damage events {d[0]} (suppressed locally), our real hits captured {d[1]} dropped {d[2]}, '
                  f'tx {d[3]} txFail {d[4]}, rx {d[5]} applied {d[6]} applyFail {d[7]}, test {d[8]}; real hits sent {sum(1 for l in ls if REAL.search(l))}')
    print('JUDGE ' + ' '.join(f'{k}={v}' for k, v in res.items()))


if __name__ == '__main__':
    main()

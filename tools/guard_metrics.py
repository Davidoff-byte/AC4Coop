"""S-guards metrics (docs/v2/design/phase3-combat.md 3a) from the host's and the guest's v2 logs of one session.

Inputs written by v2/sync/guards.cpp in host time (one PC: shared QPC):
  host  [GPose] host id=<netId> t=<us> pos=x,y,z alias=X            (up to 16 guards, 5 Hz)
  guest [GPose] copy id=<netId> t=<us> target=x,y,z actual=x,y,z    (every bound copy, 5 Hz)
  guest [Stats] guards guest ... near40=N bound40=M ... kept=k/s ...  (5 s windows)
Per guard id: rec = |target(t) - host(t - D)|, drv = |actual(t) - target(t)|, lag = |actual(t) - host(t)|, host positions
interpolated linearly between its 5 Hz samples (gaps > 600 ms skipped). Coverage = sum(bound40) / sum(near40).

  py -3.14 tools/guard_metrics.py HOST_LOG GUEST_LOG [--delay-ms 150]
"""
import argparse
import bisect
import math
import re
import sys

HOST = re.compile(r'\[GPose\] host id=([0-9A-F]+) t=(\d+) pos=([-\d.]+),([-\d.]+),([-\d.]+)')
COPY = re.compile(r'\[GPose\] copy id=([0-9A-F]+) t=(\d+) target=([-\d.]+),([-\d.]+),([-\d.]+) actual=([-\d.]+),([-\d.]+),([-\d.]+)')
STAT = re.compile(r'\[Stats\] guards guest known=(\d+) bound=(\d+) near40=(\d+) bound40=(\d+) .*?applies=(\d+) aliasSet=(\d+) kept=(\d+)/(\d+)')


def pct(v, q):
    v = sorted(v)
    return v[min(len(v) - 1, int(len(v) * q))] if v else float('nan')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('host_log'); ap.add_argument('guest_log')
    ap.add_argument('--delay-ms', type=float, default=150)
    a = ap.parse_args()
    host = {}
    for line in open(a.host_log, encoding='utf-8', errors='replace'):
        m = HOST.search(line)
        if m:
            host.setdefault(m[1], []).append((int(m[2]), (float(m[3]), float(m[4]), float(m[5]))))
    copies, near, bound, kept, ks, applies = [], 0, 0, 0, 0, 0
    for line in open(a.guest_log, encoding='utf-8', errors='replace'):
        m = COPY.search(line)
        if m:
            copies.append((m[1], int(m[2]), tuple(map(float, m.groups()[2:5])), tuple(map(float, m.groups()[5:8]))))
            continue
        m = STAT.search(line)
        if m:
            near += int(m[3]); bound += int(m[4]); applies += int(m[5]); kept += int(m[7]); ks += int(m[8])
    for v in host.values():
        v.sort()
    d = int(a.delay_ms * 1000)

    def at(gid, t):
        s = host.get(gid)
        if not s:
            return None
        ts = [x[0] for x in s]
        i = bisect.bisect_left(ts, t)
        if i == 0 or i >= len(s) or s[i][0] - s[i - 1][0] > 600000:
            return None
        (t0, p0), (t1, p1) = s[i - 1], s[i]
        f = (t - t0) / (t1 - t0)
        return tuple(x + (y - x) * f for x, y in zip(p0, p1))

    rec, drv, lag = [], [], []
    for gid, t, target, actual in copies:
        past, now = at(gid, t - d), at(gid, t)
        if past is None or now is None:
            continue
        rec.append(math.dist(target, past)); drv.append(math.dist(actual, target)); lag.append(math.dist(actual, now))
    print(f'host guards logged: {len(host)}; copy lines: {len(copies)}; matched: {len(rec)}; delay {a.delay_ms:.0f} ms')
    for name, v in (('rec', rec), ('drv', drv), ('lag', lag)):
        if v:
            print(f'{name}: p50={pct(v, .5):.3f} p95={pct(v, .95):.3f} max={max(v):.3f}')
    print(f'coverage within 40 m of the guest: {bound}/{near} = {100.0 * bound / near if near else float("nan"):.1f} %')
    print(f'alias kept: {kept}/{ks} = {100.0 * kept / ks if ks else float("nan"):.1f} %  (applies {applies})')
    return 0


if __name__ == '__main__':
    sys.exit(main())

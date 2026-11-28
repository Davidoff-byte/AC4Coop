"""S-foot metrics (docs/v2/ARCHITECTURE.md s9) from two v2 logs of one session (host + guest, same PC).

Inputs written by v2/sync/avatar.cpp at 10 Hz in host time (one PC: both copies share QPC, PeerClock offset ~10 us):
  [Pose] self t=<us> pos=x,y,z ctx=N alias=X                              (each copy's own player)
  [Pose] pup peer=P t=<us> target=x,y,z actual=x,y,z ctx=N                 (each copy's puppet of the other)
  [ActMatch] mode=actions ctx=C frames=F match=M/S (..%) rxZero=Z peer=P   (5 s windows)

For the puppet of copy A seen on copy B:
  rec  = |target(t) - selfA(t - D)|   reconstruction: the interpolated pose vs where A really was D ago (D = delay)
  drv  = |actual(t) - target(t)|      drive: where the body is vs where we put it (one frame apart by construction)
  lag  = |actual(t) - selfA(t)|       what the viewer sees vs where A is now (includes the deliberate delay)
selfA is interpolated linearly between its 10 Hz samples. Contexts: 25 = at the helm; on foot = everything else.

  py -3.14 tools/foot_metrics.py LOG_A LOG_B [--delay-ms 100]
"""
import argparse
import bisect
import math
import re
import sys

SELF = re.compile(r'\[Pose\] self t=(\d+) pos=([-\d.]+),([-\d.]+),([-\d.]+) ctx=(-?\d+)')
PUP = re.compile(r'\[Pose\] pup peer=(\d+) t=(\d+) target=([-\d.]+),([-\d.]+),([-\d.]+) actual=([-\d.]+),([-\d.]+),([-\d.]+) ctx=(-?\d+)')
MATCH = re.compile(r'\[ActMatch\] mode=actions ctx=(\d+) frames=(\d+) match=(\d+)/(\d+)(?:.*? kept=(\d+)/(\d+))?')


def load(path):
    selfs, pups, match = [], [], {}
    for line in open(path, encoding='utf-8', errors='replace'):
        m = SELF.search(line)
        if m:
            selfs.append((int(m[1]), (float(m[2]), float(m[3]), float(m[4])), int(m[5])))
            continue
        m = PUP.search(line)
        if m:
            pups.append((int(m[2]), (float(m[3]), float(m[4]), float(m[5])), (float(m[6]), float(m[7]), float(m[8])), int(m[9])))
            continue
        m = MATCH.search(line)
        if m:
            c = int(m[1]); f, ok, scored, kept, ks = match.get(c, (0, 0, 0, 0, 0))
            match[c] = (f + int(m[2]), ok + int(m[3]), scored + int(m[4]), kept + int(m[5] or 0), ks + int(m[6] or 0))
    return selfs, pups, match


def at(selfs, ts, t):
    i = bisect.bisect_left(ts, t)
    if i == 0 or i >= len(ts):
        return None
    (t0, p0, _), (t1, p1, _) = selfs[i - 1], selfs[i]
    if t1 - t0 > 400000:          # a gap (load, pause): no truth here
        return None
    f = (t - t0) / (t1 - t0)
    return tuple(a + (b - a) * f for a, b in zip(p0, p1))


def dist(a, b):
    return math.sqrt(sum((x - y) ** 2 for x, y in zip(a, b)))


def pct(v, q):
    if not v:
        return float('nan')
    v = sorted(v)
    return v[min(len(v) - 1, int(len(v) * q))]


def report(name, owner_selfs, viewer_pups, delay_us):
    ts = [s[0] for s in owner_selfs]
    rows = {'foot': {'rec': [], 'drv': [], 'lag': []}, 'helm': {'rec': [], 'drv': [], 'lag': []}}
    for t, target, actual, ctx in viewer_pups:
        past, now = at(owner_selfs, ts, t - delay_us), at(owner_selfs, ts, t)
        if past is None or now is None:
            continue
        k = rows['helm' if ctx == 25 else 'foot']
        k['rec'].append(dist(target, past)); k['drv'].append(dist(actual, target)); k['lag'].append(dist(actual, now))
    for phase, k in rows.items():
        n = len(k['rec'])
        if not n:
            continue
        print(f'{name} {phase}: n={n}  ' + '  '.join(
            f'{m} p50={pct(v, .5):.3f} p95={pct(v, .95):.3f} max={max(v):.3f}' for m, v in k.items()))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('log_a'); ap.add_argument('log_b')
    ap.add_argument('--delay-ms', type=float, default=100)
    a = ap.parse_args()
    sa, pa, ma = load(a.log_a)
    sb, pb, mb = load(a.log_b)
    d = int(a.delay_ms * 1000)
    print(f'A: {len(sa)} self, {len(pa)} pup lines; B: {len(sb)} self, {len(pb)} pup lines; delay {a.delay_ms:.0f} ms')
    report("A's puppet on B", sa, pb, d)
    report("B's puppet on A", sb, pa, d)
    for name, m in (('on A (B\'s actions)', ma), ('on B (A\'s actions)', mb)):
        foot = [(c, v) for c, v in sorted(m.items()) if c != 25]
        ok = sum(v[1] for _, v in foot); scored = sum(v[2] for _, v in foot)
        kept = sum(v[3] for _, v in foot); ks = sum(v[4] for _, v in foot)
        detail = ' '.join(f'ctx{c}={v[1]}/{v[2]} kept {v[3]}/{v[4]}' for c, v in sorted(m.items()))
        print(f'alias match {name}: on foot {ok}/{scored} = {100.0 * ok / scored if scored else float("nan"):.1f} %, '
              f'kept {kept}/{ks} = {100.0 * kept / ks if ks else float("nan"):.1f} %  [{detail}]')
    return 0


if __name__ == '__main__':
    sys.exit(main())

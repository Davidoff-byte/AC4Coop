"""Judge [Net] ClockLowRtt from the joiner's [Stats] clock lines (docs/v2/evidence/clock-2026-12-09.md).

On one PC both copies read the same QPC clock, so the true offset is 0 and each logged level is its own error.
Every line carries both PeerClock levels (all samples, lowest-rtt quarter), whichever mode is on.

  py -3.14 tools/clock_judge.py <joiner log> [<joiner log> ...]
  py -3.14 tools/clock_judge.py test
"""
import re
import sys

CLOCK = re.compile(r'\[Stats\] clock peer=0 all=(-?\d+) low=(-?\d+) ')
MIN_LINES, MIN_RUNS, BAR, SLACK = 20, 3, 2000, 200


def p95(xs):
    xs = sorted(abs(x) for x in xs)
    return xs[int(len(xs) * 0.95)] if xs else None


def judge_runs(runs):
    """runs: [(name, [(all, low), ...])] -> dict of verdicts."""
    ok = [(n, v) for n, v in runs if len(v) >= MIN_LINES]
    worse, biased = 0, 0
    for n, v in runs:
        if len(v) < MIN_LINES:
            print(f'  {n}: {len(v)} lines (< {MIN_LINES}), not counted')
            continue
        pa, pl = p95([a for a, _ in v]), p95([l for _, l in v])
        w = pl > pa + SLACK
        worse += w; biased += pa > BAR
        print(f'  {n}: {len(v)} lines, p95 |all| {pa} us, |low| {pl} us{"  <- low worse" if w else ""}')
    pool_a = p95([a for _, v in ok for a, _ in v])
    pool_l = p95([l for _, v in ok for _, l in v])
    print(f'runs {len(ok)}, pooled p95 |all| {pool_a} us, |low| {pool_l} us; runs with |all| p95 > {BAR}: {biased}')
    v = len(ok) >= MIN_RUNS
    r = {'V': v, 'CL1': v and pool_l <= BAR, 'CL2': v and worse == 0, 'biased': biased}
    r['verdict'] = ('INCONCLUSIVE' if not v else 'PASS' if r['CL1'] and r['CL2'] else 'FAIL') + \
        ('' if not v or biased else ' (no harm only: no run had the bias)')
    return r


def read(p):
    out = []
    for l in open(p, encoding='utf-8', errors='replace'):
        m = CLOCK.search(l)
        if m:
            out.append((int(m.group(1)), int(m.group(2))))
    return out


def test():
    good = [(f'r{i}', [(3600 if i == 0 else 300, 400)] * 30) for i in range(3)]
    r = judge_runs(good); assert r['verdict'] == 'PASS', r
    r = judge_runs(good[:2]); assert r['verdict'] == 'INCONCLUSIVE', r                    # too few runs
    bad = good[:2] + [('r2', [(300, 900)] * 30)]
    r = judge_runs(bad); assert not r['CL2'] and r['verdict'] == 'FAIL', r               # low worse than all in a run
    high = [(f'r{i}', [(3600, 2500)] * 30) for i in range(3)]
    r = judge_runs(high); assert not r['CL1'] and r['verdict'] == 'FAIL', r              # low over the bar
    calm = [(f'r{i}', [(300, 300)] * 30) for i in range(3)]
    r = judge_runs(calm); assert r['verdict'].startswith('PASS (no harm only'), r
    short = good[:2] + [('r2', [(0, 0)] * 5)]
    r = judge_runs(short); assert r['verdict'] == 'INCONCLUSIVE', r                      # a short run does not count
    assert CLOCK.search('  1.0 1 I [Stats] clock peer=0 all=-3612 low=-410 slope=0.1 ppm mode=all').groups() == ('-3612', '-410')
    print('clock_judge self-test PASS')


def main():
    if sys.argv[1:] == ['test']:
        return test()
    r = judge_runs([(p, read(p)) for p in sys.argv[1:]])
    print(' '.join(f'{k}={v}' for k, v in r.items() if k != 'verdict'))
    print(f'ClockLowRtt {r["verdict"]}')


if __name__ == '__main__':
    main()

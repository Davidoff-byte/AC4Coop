"""anim_identity.py - does the partner's body play the same animation, at the same point, as the real player?

krys 2026-12-13: "it has to be near 100% identical". foot_metrics' "kept" only says the puppet still plays the action we
targeted; this compares what the puppet actually plays with what the owner played, sample by sample.

Inputs (10 Hz, host time, v2/sync/avatar.cpp; fields cur=/cr= and ratio= from asi after 3bd63c4):
  owner log:  [Pose] self t=<us> pos=.. ctx=<c> alias=<A> ratio=<r>
  viewer log: [Pose] pup peer=<p> t=<us> target=.. actual=.. ctx=<c> rx=.. applied=.. at=.. cur=<A> cr=<r>

The puppet runs the owner's stream late by the network + interpolation delay, so the owner is read at t - d for the d
(0..600 ms, 20 ms steps) that maximises I1, reported. Owner samples are linearly interpolated in ratio when both
neighbours play the same action, else the nearer one is used. On foot = ctx != 25, owner alias != 0.

Bars, written before any run that logs these fields:
  I1 action identity: puppet cur == owner alias(t - d) on >= 98 % of on-foot samples (>= 200 samples, else INVALID)
  I2 phase: where I1 holds, |cr - ratio(t - d)| (wrapped to [0, 0.5]) p95 <= 0.10
Exit 0 PASS, 1 FAIL, 2 INVALID.

  py tools\\anim_identity.py <owner phase1 log> <viewer phase1 log>
"""
import bisect
import math
import re
import sys

SELF = re.compile(r"\[Pose\] self t=(\d+) .* ctx=(-?\d+) alias=([0-9A-F]{8}) ratio=([-\d.]+)")
PUP = re.compile(r"\[Pose\] pup peer=\d+ t=(\d+) .* ctx=(-?\d+) rx=.* cur=([0-9A-F]{8}) cr=([-\d.]+)")


def load(path, rx):
    out = []
    for line in open(path, encoding="utf-8", errors="replace"):
        m = rx.search(line)
        if m:
            out.append((int(m.group(1)), int(m.group(2)), int(m.group(3), 16), float(m.group(4))))
    out.sort()
    return out


def owner_at(selfs, ts, t):
    i = bisect.bisect_left(ts, t)
    if i == 0 or i >= len(selfs):
        return None
    a, b = selfs[i - 1], selfs[i]
    if b[0] - a[0] > 250_000:
        return None
    if a[2] == b[2] and a[3] >= 0 and b[3] >= 0 and b[3] >= a[3]:
        f = (t - a[0]) / (b[0] - a[0])
        return (a[1], a[2], a[3] + f * (b[3] - a[3]))
    return a[1:] if t - a[0] <= b[0] - t else b[1:]


def wrap(d):
    d = abs(d) % 1.0
    return min(d, 1.0 - d)


def score(selfs, ts, pups, d):
    rows = []
    for t, ctx, cur, cr in pups:
        if ctx == 25:
            continue
        o = owner_at(selfs, ts, t - d)
        if o is None or o[0] == 25 or o[1] == 0:
            continue
        rows.append((cur == o[1], wrap(cr - o[2]) if cr >= 0 and o[2] >= 0 else None))
    return rows


def main(owner_log, viewer_log):
    selfs, pups = load(owner_log, SELF), load(viewer_log, PUP)
    if not selfs or not pups:
        print(f"INVALID: no ratio=/cur= fields ({len(selfs)} owner, {len(pups)} puppet samples): asi older than 3bd63c4?")
        return 2
    ts = [s[0] for s in selfs]
    best = max(range(0, 600_001, 20_000), key=lambda d: sum(r[0] for r in score(selfs, ts, pups, d)))
    rows = score(selfs, ts, pups, best)
    if len(rows) < 200:
        print(f"INVALID: {len(rows)} on-foot samples (need 200)")
        return 2
    same = sum(r[0] for r in rows)
    i1 = same / len(rows)
    ph = sorted(r[1] for r in rows if r[0] and r[1] is not None)
    p95 = ph[min(len(ph) - 1, int(math.ceil(0.95 * len(ph))) - 1)] if ph else float("nan")
    ok1, ok2 = i1 >= 0.98, bool(ph) and p95 <= 0.10
    print(f"delay {best / 1000:.0f} ms (best I1)")
    print(f"I1 action identity {same}/{len(rows)} = {i1 * 100:.1f} %  {'PASS' if ok1 else 'FAIL'}")
    print(f"I2 phase |dr| p95 {p95:.3f} over {len(ph)} identical samples  {'PASS' if ok2 else 'FAIL'}")
    print("VERDICT:", "PASS" if ok1 and ok2 else "FAIL")
    return 0 if ok1 and ok2 else 1


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1], sys.argv[2]))

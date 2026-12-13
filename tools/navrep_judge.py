"""navrep_judge.py - oracle for the movement SDK PoC ([Coop] NavReplica, docs/v2/design/nav-replica.md).

Reads the viewer's phase1 log, i.e. the copy that shows the partner's body with NavReplica=1:
  [Pose] pup peer=<id> t=<host us> target=x,y,z actual=x,y,z ctx=<c> ...   (10 Hz, sync/avatar.cpp)
  [NavRep] frames .. calls .. snaps .. blends ..                           (~2 s, engine/puppet_drive.cpp DriveNav)

Over the ground samples (ctx 4), after the first 2 s of each ground segment:
  C1 own movement: the body's path, leaving out sample steps > 1 m (snaps), is 80-120 % of the target's path
     over the samples where the target moves (> 0.5 m/s);
  C2 no snap inside a moving stretch: 0 steps > 1 m while the target moves;
  C3 p95 planar error target-actual <= 1.0 m;
  C4 the drive ran: last [NavRep] has calls > 0 and notReady == 0 (else INVALID, not FAIL).
  C5 the engine walked it (added after run 1, 2026-12-13, before run 2): blend writes moved the body <= 25 % of the target
     path (blendM in [NavRep], logged from asi after 2cc1ebe; missing on older logs = C5 UNKNOWN, not PASS).
These are v1's checks (docs/design/native-replica.md "Oracle"), written before any v2 run. Exit 0 PASS, 1 FAIL, 2 INVALID.

  py tools\\navrep_judge.py <phase1_log>
"""
import math
import re
import sys

POSE = re.compile(r"\[Pose\] pup peer=(\d+) t=(\d+) target=([-\d.]+),([-\d.]+),([-\d.]+) "
                  r"actual=([-\d.]+),([-\d.]+),([-\d.]+) ctx=(-?\d+)")
NAV = re.compile(r"\[NavRep\] frames (\d+) calls (\d+) snaps (\d+) blends (\d+) skips (\d+) notReady (\d+)")
BLEND = re.compile(r"\[NavRep\] .* blendM ([\d.]+)")


def pct(v, q):
    if not v:
        return float("nan")
    s = sorted(v)
    return s[min(len(s) - 1, int(math.ceil(q * len(s))) - 1)]


def main(path):
    samples, nav, blend_m = [], None, None
    for line in open(path, encoding="utf-8", errors="replace"):
        m = POSE.search(line)
        if m:
            g = m.groups()
            samples.append((int(g[1]), tuple(map(float, g[2:5])), tuple(map(float, g[5:8])), int(g[8])))
        m = BLEND.search(line)
        if m:
            blend_m = float(m.group(1))
        m = NAV.search(line)
        if m:
            nav = tuple(map(int, m.groups()))
    if nav is None or nav[1] == 0 or nav[5] != 0:
        print(f"INVALID: the nav drive did not run (last [NavRep] = {nav})")
        return 2
    errs, own, tgt, snaps_moving, seg_start = [], 0.0, 0.0, 0, None
    for prev, cur in zip(samples, samples[1:]):
        if cur[3] != 4 or prev[3] != 4:
            seg_start = None
            continue
        if seg_start is None:
            seg_start = cur[0]
        if cur[0] - seg_start < 2_000_000:
            continue
        dt = (cur[0] - prev[0]) / 1e6
        if dt <= 0 or dt > 0.5:
            continue
        tstep = math.dist(cur[1][:2], prev[1][:2])
        astep = math.dist(cur[2][:2], prev[2][:2])
        moving = tstep / dt > 0.5
        errs.append(math.dist(cur[1][:2], cur[2][:2]))
        if moving:
            tgt += tstep
            if astep > 1.0:
                snaps_moving += 1
            else:
                own += astep
    if not errs or tgt < 5.0:
        print(f"INVALID: too little ground movement to judge ({len(errs)} samples, target path {tgt:.1f} m)")
        return 2
    ratio = own / tgt
    p95 = pct(errs, 0.95)
    c1, c2, c3 = 0.8 <= ratio <= 1.2, snaps_moving == 0, p95 <= 1.0
    print(f"C1 own/target path {own:.1f}/{tgt:.1f} m = {ratio * 100:.0f} %  {'PASS' if c1 else 'FAIL'}")
    print(f"C2 snaps while moving {snaps_moving}  {'PASS' if c2 else 'FAIL'}")
    print(f"C3 p95 error {p95:.2f} m over {len(errs)} samples  {'PASS' if c3 else 'FAIL'}")
    print(f"C4 nav ran: frames {nav[0]} calls {nav[1]} snaps {nav[2]} blends {nav[3]} skips {nav[4]}  PASS")
    if blend_m is None:
        c5 = None
        print("C5 blend share UNKNOWN (no blendM in this log)")
    else:
        c5 = blend_m <= 0.25 * tgt
        print(f"C5 blend writes {blend_m:.1f} m = {blend_m / tgt * 100:.0f} % of the target path  {'PASS' if c5 else 'FAIL'}")
    ok = c1 and c2 and c3 and c5 is not False
    if ok and c5 is None:
        print("VERDICT: PASS (C1-C4; C5 unknown)")
        return 0
    print("VERDICT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))

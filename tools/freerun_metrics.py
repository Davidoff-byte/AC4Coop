"""S-freerun metrics from two v2 logs of one session (host + guest, same PC). Reads the same lines as foot_metrics.py
([Pose] self / [Pose] pup at 10 Hz in host time, [ActMatch] in 5 s windows; v2/sync/avatar.cpp) and adds:

  per-context puppet error   rec / drv / lag split by the puppet's context (the owner's ctx sent on the wire)
  vertical drive             |actual.z - target.z|  (feet on the owner's height: the body is where we put it in z)
  snaps                      per 10 Hz step: |d(actual) - d(owner D ago)| > --snap m (a visible pop the owner did not make);
                             steps where the owner itself moved > 5 m in 100 ms (a teleport) and the next 2 s are skipped
  owner coverage             the owner's own seconds per context and its z range (the run is VALID only if it climbed)

  py -3.14 tools/freerun_metrics.py HOST_LOG GUEST_LOG [--delay-ms 100] [--snap 0.5]
Prints one 'FR ...' summary line per direction that S-freerun.ps1 judges.
"""
import argparse
import bisect
import math
import sys

import re

import foot_metrics as fm

# amendment 1 (2026-12-07, after run 1, before run 2): the pup line's 'actual' is the previous tick's plan, so
# |actual - target| is one frame of the owner's motion (run 1: the guest ran 25-29 Hz, 7 m/s -> ~0.25 m), not an error.
# The own update now logs what it applied and the sample time of that plan: applied error = |applied - owner(at)|.
APP = re.compile(r'\[Pose\] pup peer=(\d+) t=(\d+) .* applied=([-\d.]+),([-\d.]+),([-\d.]+) at=(-?\d+)')


def load_applied(path):
    out = []
    for line in open(path, encoding='utf-8', errors='replace'):
        m = APP.search(line)
        if m and int(m[6]) > 0:
            out.append((int(m[2]), (float(m[3]), float(m[4]), float(m[5])), int(m[6])))
    return out


def owner_cover(selfs):
    ctx = {}
    for i in range(1, len(selfs)):
        dt = (selfs[i][0] - selfs[i - 1][0]) / 1e6
        if 0 < dt < 0.4:
            ctx[selfs[i][2]] = ctx.get(selfs[i][2], 0.0) + dt
    zs = [s[1][2] for s in selfs]
    return ctx, (min(zs) if zs else float('nan')), (max(zs) if zs else float('nan'))


def applied(name, owner_selfs, viewer_app, ctx_of, snap_m):
    ts = [s[0] for s in owner_selfs]
    err, errz, snaps, steps, skip_until, prev, worst = [], [], 0, 0, 0, None, []
    for t, pos, at in viewer_app:
        own = fm.at(owner_selfs, ts, at)
        if own is None or ctx_of(t) == 25:
            prev = None
            continue
        err.append(fm.dist(pos, own)); errz.append(abs(pos[2] - own[2]))
        if prev is not None and 0 < t - prev[0] <= 150000:
            dow = tuple(a - b for a, b in zip(own, prev[2]))
            if math.sqrt(sum(x * x for x in dow)) > 5.0:
                skip_until = t + 2000000
            elif t >= skip_until:
                dpu = tuple(a - b for a, b in zip(pos, prev[1]))
                s = math.sqrt(sum((a - b) ** 2 for a, b in zip(dpu, dow)))
                steps += 1
                if s > snap_m:
                    snaps += 1; worst.append((s, t))
        prev = (t, pos, own)
    worst.sort(reverse=True)
    print(f'{name} applied: n={len(err)} err p50={fm.pct(err, .5):.3f} p95={fm.pct(err, .95):.3f} max={max(err) if err else float("nan"):.3f} '
          f'errz p95={fm.pct(errz, .95):.3f}; snaps {snaps}/{steps}' + (' worst ' + ' '.join(f'{s:.2f}m@t{t // 1000}ms' for s, t in worst[:5]) if worst else ''))
    return err, errz, snaps, steps


def direction(name, owner_selfs, viewer_pups, delay_us, snap_m):
    ts = [s[0] for s in owner_selfs]
    per = {}
    allv = {'rec': [], 'drv': [], 'drvz': [], 'lag': []}
    snaps, steps, skip_until = 0, 0, 0
    prev = None
    worst = []
    for t, target, actual, ctx in viewer_pups:
        past, now = fm.at(owner_selfs, ts, t - delay_us), fm.at(owner_selfs, ts, t)
        if past is None or now is None:
            prev = None
            continue
        if ctx == 25:      # the helm is judged elsewhere (S-sea-*)
            prev = None
            continue
        k = per.setdefault(ctx, {'rec': [], 'drv': [], 'drvz': [], 'lag': []})
        v = {'rec': fm.dist(target, past), 'drv': fm.dist(actual, target), 'drvz': abs(actual[2] - target[2]),
             'lag': fm.dist(actual, now)}
        for m, x in v.items():
            k[m].append(x); allv[m].append(x)
        if prev is not None and 0 < t - prev[0] <= 150000:
            dow = tuple(a - b for a, b in zip(past, prev[2]))
            if math.sqrt(sum(x * x for x in dow)) > 5.0:
                skip_until = t + 2000000
            elif t >= skip_until:
                dpu = tuple(a - b for a, b in zip(actual, prev[1]))
                s = math.sqrt(sum((a - b) ** 2 for a, b in zip(dpu, dow)))
                steps += 1
                if s > snap_m:
                    snaps += 1
                    worst.append((s, t, ctx))
        prev = (t, actual, past)
    print(f'{name}: per context (n, rec p95, drv p95, drvz p95, lag p95):')
    for c in sorted(per):
        k = per[c]
        print(f'  ctx{c}: n={len(k["rec"])} rec={fm.pct(k["rec"], .95):.3f} drv={fm.pct(k["drv"], .95):.3f} '
              f'drvz={fm.pct(k["drvz"], .95):.3f} lag={fm.pct(k["lag"], .95):.3f} max drv={max(k["drv"]):.3f}')
    worst.sort(reverse=True)
    if worst:
        print(f'  worst snaps: ' + ' '.join(f'{s:.2f}m@t{t // 1000}ms/ctx{c}' for s, t, c in worst[:6]))
    return allv, snaps, steps


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('host_log'); ap.add_argument('guest_log')
    ap.add_argument('--delay-ms', type=float, default=100)
    ap.add_argument('--snap', type=float, default=0.5)
    a = ap.parse_args()
    sh, ph, mh = fm.load(a.host_log)
    sg, pg, mg = fm.load(a.guest_log)
    ah, ag = load_applied(a.host_log), load_applied(a.guest_log)
    d = int(a.delay_ms * 1000)
    for tag, owner, viewer_pups, viewer_match, viewer_app in (('host->guest', sh, pg, mg, ag), ('guest->host', sg, ph, mh, ah)):
        cov, zmin, zmax = owner_cover(owner)
        print(f'{tag}: owner seconds by ctx ' + ' '.join(f'ctx{c}={s:.0f}' for c, s in sorted(cov.items())) +
              f'; owner z {zmin:.1f}..{zmax:.1f}')
        allv, snaps, steps = direction(tag, owner, viewer_pups, d, a.snap)
        pts = [p[0] for p in viewer_pups]
        def ctx_of(t, pts=pts, vp=viewer_pups):
            i = bisect.bisect_left(pts, t)
            return vp[min(i, len(vp) - 1)][3] if vp else 0
        aerr, aerrz, asnaps, asteps = applied(tag, owner, viewer_app, ctx_of, a.snap)
        amin = asteps / 600.0
        foot = [(c, v) for c, v in sorted(viewer_match.items()) if c != 25]
        worst_kept = None
        for c, v in foot:
            if v[4] >= 200:
                p = 100.0 * v[3] / v[4]
                if worst_kept is None or p < worst_kept[1]:
                    worst_kept = (c, p, v[3], v[4])
        detail = ' '.join(f'ctx{c}={v[3]}/{v[4]}' for c, v in foot)
        n = len(allv['rec'])
        minutes = steps / 600.0
        wk = f'ctx{worst_kept[0]} {worst_kept[2]}/{worst_kept[3]} = {worst_kept[1]:.1f} %' if worst_kept else 'none'
        print(f'  alias kept by ctx: {detail}')
        print(f'FR {tag}: n={n} climb_s={cov.get(30, 0.0):.0f} zrange={zmax - zmin:.1f} '
              f'rec_p95={fm.pct(allv["rec"], .95):.3f} drv_p95={fm.pct(allv["drv"], .95):.3f} '
              f'drvz_p95={fm.pct(allv["drvz"], .95):.3f} lag_p95={fm.pct(allv["lag"], .95):.3f} '
              f'snaps={snaps} steps={steps} snaps_per_min={snaps / minutes if minutes else float("nan"):.2f} worst_kept={wk} '
              f'app_p95={fm.pct(aerr, .95):.3f} appz_p95={fm.pct(aerrz, .95):.3f} app_snaps={asnaps} app_steps={asteps} '
              f'app_snaps_per_min={asnaps / amin if amin else float("nan"):.2f}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
